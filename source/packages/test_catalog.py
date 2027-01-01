"""Local fixtures only. No signing secret is saved or fetched."""
import sys
from pathlib import Path
from unittest.mock import patch
from urllib.error import URLError
import catalog as c

out = Path(sys.argv[1])
key = c.Ed25519PrivateKey.generate()
pub = key.public_key()
c.export_root(out / "test_root.h", pub)
counter = Path("dev/examples/counter.c").read_bytes().replace(b"\r\n", b"\n")
v1, v2 = [(out / f"elapsed{i}.o").read_bytes() for i in (1, 2)]


def package(name, seq, version, elf, source=counter, profile=None, program=c.FILTER):
    driver = profile or (1, c.PROFILES["quiet"])
    blob = c.build(key, seq + 2, 1000, 2000, [(version, elf), (1, source), driver, (1, program)])
    (out / name).write_bytes(blob)
    return blob


a = package("v1.cat", 1, 1, v1)
b = package("v2.cat", 2, 2, v2)
package("reissued.cat", 3, 2, v2)
package("downgrade.cat", 4, 1, v1)
package("foreign.cat", 4, 2, b"not a trusted executable")
package("invalid-c.cat", 4, 2, v2, b"int main() { syscall(1); }")
unsafe = package("invalid-profile.cat", 4, 2, v2, profile=(2,c.PROFILES["quiet"][:24]+bytes([100])+bytes(7)))
package("profile-update.cat", 4, 2, v2, profile=(2, c.PROFILES["soft"]))
package("profile-rollback.cat", 5, 2, v2)
package("profile-conflict.cat", 5, 2, v2, profile=(2,c.PROFILES["quiet"]))
bad_filter = package("filter-op.cat", 3, 2, v2, program=c.FILTER_MAGIC+bytes((4,3,1,0)))
package("filter-twice.cat", 3, 2, v2, program=c.FILTER+c.FILTER[8:12])
package("filter-range.cat", 3, 2, v2, program=c.FILTER_MAGIC+bytes((1,3,31,0)))
# A driver update needs a newer profile and supplies different filter code.
upgrade = c.build(key, 5, 1000, 2000, [(2, v2), (1, counter), (2, c.PROFILES["soft"]),
                                       (2, c.FILTER_MAGIC+bytes((3,3,64,0)))])
(out / "filter-update.cat").write_bytes(upgrade)
bad = bytearray(b[:c.SIGNED])
bad[32+3*c.ENTRY.size+40] = 0
(out / "missing-dependency.cat").write_bytes(bad + key.sign(bytes(bad)) + b[c.PREFIX:])
bad = bytearray(b[:c.SIGNED])
bad[32 + 40] = 1  # undeclared dependency
(out / "dependency.cat").write_bytes(bad + key.sign(bytes(bad)) + b[c.PREFIX:])
(out / "forged.cat").write_bytes(b[:c.SIGNED] + bytes(64) + b[c.PREFIX:])
(out / "corrupt.cat").write_bytes(b[:-1] + bytes([b[-1] ^ 1]))
(out / "short.cat").write_bytes(b[:-20])
(out / "trailing.cat").write_bytes(b + b"X")


def reject(fn, *args):
    try:
        fn(*args)
    except (ValueError, c.InvalidSignature, OSError):
        return
    raise AssertionError("bad input accepted")


one = c.verify(a, pub, 1000)
two = c.verify(b, pub, 1999)
c.forward(one, two)
reject(c.forward, two, one)
reject(c.verify, b, pub, 2000)
reject(c.verify, b, pub, 999)
reject(c.verify, a, pub, 1000, 4)
reject(c.verify, b, c.Ed25519PrivateKey.generate().public_key(), 1200)
reject(c.verify, b + b"X", pub, 1200)
reject(c.verify, unsafe, pub, 1200)
reject(c.verify, bad_filter, pub, 1200)
reject(c.verify, (out / "missing-dependency.cat").read_bytes(), pub, 1200)
assert c.filter_valid(c.FILTER) and c.filter_valid(c.FILTER_MAGIC+bytes((3,2,127,0)))
for program in (c.FILTER[:-1], c.FILTER_MAGIC, c.FILTER+bytes((1,1,8,0)),
                c.FILTER_MAGIC+bytes((3,2,128,0)), c.FILTER_MAGIC+bytes((1,4,9,0)),
                c.FILTER_MAGIC+bytes((2,2,9,1))):
    assert not c.filter_valid(program)
for url in ("http://github.com/a", "https://github.com.evil.test", "https://github.com:8080",
            "https://token@github.com/", "file:///tmp/signed.cat"):
    reject(c.check_url, url)
reject(c.fetch, "../../not-a-release")
with patch.object(c.urllib.request, "build_opener") as create:
    client = create.return_value
    response = client.open.return_value.__enter__.return_value
    response.status = 200
    response.geturl.return_value = "https://release-assets.githubusercontent.com/test"
    response.headers = {"Content-Length": str(len(b))}
    response.read.return_value = b
    assert c.fetch("v21.0") == b
    client.open.assert_called_once_with(c.REPO + "v21.0/native.cat", timeout=15)
    response.read.assert_called_once_with(c.LIMIT + 1)
    response.read.return_value = b[:-1]
    reject(c.fetch, "v21.0")
    response.headers = {"Content-Length": str(c.LIMIT + 1)}
    reject(c.fetch, "v21.0")
    client.open.side_effect = URLError("offline")
    reject(c.fetch, "v21.0")
print("PASS signed metadata, tag and redirect policy, interrupted and oversized GitHub downloads")


def cli(*args):
    with patch.object(sys, "argv", ["catalog.py", "--root", str(out / "owner.h"), *map(str, args)]):
        c.main()


# Exercise the documented owner workflow. Keep the signing PEM in memory.
public = out / "owner-public.pem"
public.write_bytes(pub.public_bytes(c.ser.Encoding.PEM, c.ser.PublicFormat.SubjectPublicKeyInfo))
cli("pin", public)
reject(cli, "pin", public)
owner = out / "owner.cat"
private = key.private_bytes(c.ser.Encoding.PEM, c.ser.PrivateFormat.PKCS8, c.ser.NoEncryption())


def sign(generation, version, source="dev/examples/counter.c"):
    with patch.object(Path, "read_bytes", return_value=private):
        cli("pack", "--key", "memory.pem", "--generation", generation,
            "--counter", source, "--counter-version", version, owner)


reject(sign, 2, 1)
sign(3, 1)
cli("verify", owner, "--minimum", 3)
reject(cli, "verify", owner, "--minimum", 4)
first = owner.read_bytes()
changed = out / "changed.c"
changed.write_bytes(b"int main(void) { return 42; }\n")
reject(sign, 4, 1, changed)
assert owner.read_bytes() == first
sign(4, 2, changed)
second = owner.read_bytes()
with patch.object(c, "fetch", return_value=first):
    reject(cli, "fetch", "v2", owner)
    assert owner.read_bytes() == second
    cli("fetch", "v2", out / "fresh.cat", "--minimum", 3)
    assert (out / "fresh.cat").read_bytes() == first
print("PASS owner key pin, signed release, immutable versions, minimum generation and saved rollback floor")
seed = Path("packages/seed/native.cat").read_bytes()
assert seed == Path("../docs/catalog/native.cat").read_bytes(), "published and offline catalogues differ"
generation, entries = c.verify(seed, c.read_root(c.ROOT), c.HEADER.unpack_from(seed)[3])
assert generation >= 4 and entries[0][0] == 2 and len(entries) == 4
pin = Path("packages/seed/elapsed_pin.h").read_text("ascii")
release = bytes(int(x, 16) for x in c.re.findall(r"0x([0-9a-f]{1,2})", pin))
profile_start = c.PREFIX + len(release) + len(counter)
assert seed[c.PREFIX:profile_start] == release + counter
assert seed[profile_start:profile_start+32] in c.PROFILES.values()
assert c.filter_valid(seed[profile_start+32:])
(out / "release.cat").write_bytes(seed)
print("PASS published and offline catalogues match Elapsed, Counter, audio profile and HDA filter")

# Compact, signed NCATv2 for the old receipt and cache readers.
import zlib
old = Path("../docs/catalog/native-21.1.cat").read_bytes()
previous = c.verify(old, c.read_root(c.ROOT), c.HEADER.unpack_from(old)[3])
c.forward(previous, (generation, entries))
assert len(previous[1]) == 3 and old[336:] == release + counter + c.PROFILES["quiet"]
header = c.HEADER.pack(c.LEGACY, 3, 3, 1000, 2000) + b[c.HEADER.size:c.SIGNED-c.ENTRY.size]
v2_bundle = header + key.sign(header) + b[c.PREFIX:-len(c.FILTER)]
assert len(c.verify(v2_bundle, pub, 1200)[1]) == 3
folder = out / "previous/workspace/.native-apps/elapsed"
(folder / "v2").mkdir(parents=True)
(folder / "v2/elapsed.o").write_bytes(v2)
(out / "previous/usb").mkdir()
(out / "previous/usb/native.cat").write_bytes(v2_bundle)
record = v2_bundle[:336] + c.struct.pack("<QII", 1, 0, 0)
(folder / "state.0").write_bytes(record + c.struct.pack("<II", zlib.crc32(record), 0))

# Build an authentic v21.0 receipt around the archived reviewed manifest.
legacy = Path("../docs/catalog/native-21.0.cat").read_bytes()
assert c.hashlib.sha256(legacy).hexdigest() == "4d10d2155e3f15f7588973d50e15549380b6af264e65c2462b8edac9ddfccfad"
folder = out / "legacy/workspace/.native-apps/elapsed"
(folder / "v2").mkdir(parents=True)
(folder / "v2/elapsed.o").write_bytes(legacy[256:256+len(release)])
record = legacy[:256] + c.struct.pack("<QII", 1, 0, 0)
(folder / "state.0").write_bytes(record + c.struct.pack("<II", zlib.crc32(record), 0))
(out / "legacy/workspace/native.cat").write_bytes(legacy)
