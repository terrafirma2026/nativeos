#!/usr/bin/env python3
"""Create, verify or fetch a Native app catalogue. Requires Python cryptography."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import ssl
import struct
import tempfile
import time
from urllib.parse import urlsplit
import urllib.request

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey, Ed25519PublicKey

ROOT = Path(__file__).resolve().parent / "release.h"
PIN = ROOT.parent / "seed" / "elapsed_pin.h"
LEGACY = b"NCATv2\r\n"
MAGIC = b"NCATv3\r\n"
HEADER = struct.Struct("<8sIIQQ")
ENTRY = struct.Struct("<16sIIIIIIII32s")
# ID, kind, architecture, required services and hard byte cap.
APPS = ((b"elapsed", 1, 1, 3, 4096), (b"counter", 2, 0, 0, 2048),
        (b"alc255", 3, 0, 0, 32), (b"hdafilter", 4, 0, 4, 64))
DEPS = (0, 0, 0, 1 << 2)
SIGNED = HEADER.size + ENTRY.size * len(APPS)
PREFIX = SIGNED + 64
LIMIT = PREFIX + sum(row[-1] for row in APPS)
# Two reviewed speaker and headphone preview caps. No codec commands.
PROFILES = {name: struct.pack("<8sIIIIBB6x", b"NHA255v1", 0xa2f08086, 0x04030000,
                              0x07a31028, 0x10ec0255, speaker, headset)
            for name, speaker, headset in (("quiet", 30, 20), ("soft", 20, 15))}
# Matched HDA stream filter. Instructions select output pins, never registers.
# Ramp speakers in over 512 samples, headphones over 1024, both out over 512.
FILTER_MAGIC = b"NHAF01\r\n"
FILTER = FILTER_MAGIC + bytes((1, 1, 9, 0, 1, 2, 10, 0, 2, 3, 9, 0))
REPO = "https://github.com/terrafirma2026/nativeos/releases/download/"
HOSTS = {"github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def filter_valid(blob):
    if not (12 <= len(blob) <= 64 and len(blob) % 4 == 0 and blob.startswith(FILTER_MAGIC)):
        return False
    used = [0, 0, 0]
    for op, pins, arg, reserved in struct.iter_unpack("4B", blob[8:]):
        if op not in (1, 2, 3) or pins not in (1, 2, 3) or reserved or used[op - 1] & pins:
            return False
        if not (1 <= arg <= 127 if op == 3 else 6 <= arg <= 12):
            return False
        used[op - 1] |= pins
    return True


def raw_key(key):
    return key.public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)


def owner_path(path):
    require(os.name == "nt", "Windows DPAPI is required")
    path = path.resolve()
    require(not any((p / ".git").exists() for p in path.parents), "vault must be outside Git")
    return path


def owner_key(path):
    import win32crypt
    label, raw = win32crypt.CryptUnprotectData(owner_path(path).read_bytes(), None, None, None, 1)
    require(label == "NativeOS catalogue v2", "unexpected key purpose")
    return Ed25519PrivateKey.from_private_bytes(raw)


def owner_create(path, root):
    import win32crypt
    path = owner_path(path)
    require(not root.exists() and root.resolve() != path, "choose a new public header")
    key = Ed25519PrivateKey.generate()
    raw = key.private_bytes(ser.Encoding.Raw, ser.PrivateFormat.Raw, ser.NoEncryption())
    # CRYPTPROTECT_UI_FORBIDDEN only. Never set CRYPTPROTECT_LOCAL_MACHINE.
    blob = win32crypt.CryptProtectData(raw, "NativeOS catalogue v2", None, None, None, 1)
    with path.open("xb") as f:
        f.write(blob)
        f.flush()
        os.fsync(f.fileno())
    public = owner_key(path).public_key()
    require(raw_key(public) == raw_key(key.public_key()), "DPAPI round trip failed")
    export_root(root, public)


def export_root(path, key):
    values = ",".join(f"0x{x:02x}" for x in raw_key(key))
    path.write_text("// Ed25519 catalogue verification key. Keep the signing key offline.\n"
                    f"static const unsigned char store_root[32]={{{values}}};\n", encoding="ascii", newline="\n")


def read_root(path):
    data = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", path.read_text("ascii")))
    require(len(data) == 32, "invalid public key header")
    return Ed25519PublicKey.from_public_bytes(data)


def pinned_elapsed():
    values = re.findall(r"0x([0-9a-f]{1,2})", PIN.read_text("ascii"))
    blob = bytes(int(x, 16) for x in values)
    require(0 < len(blob) <= APPS[0][-1], "invalid reviewed object")
    return blob


def build(key, generation, issued, expires, packages):
    require(0 < generation <= 0xffffffff and 0 < issued < expires, "invalid generation or dates")
    header = HEADER.pack(MAGIC, generation, len(APPS), issued, expires)
    payload = b""
    for (name, kind, arch, services, cap), (version, data), deps in zip(APPS, packages, DEPS, strict=True):
        require(0 < version <= 0xffffffff and 0 < len(data) <= cap, "version or size out of range")
        header += ENTRY.pack(name, version, kind, arch, 1, 1, services, deps, len(data),
                             hashlib.sha256(data).digest())
        payload += data
    return header + key.sign(header) + payload


def verify(data, key, now, floor=3):
    require(PREFIX - ENTRY.size < len(data) <= LIMIT, "truncated or oversized catalogue")
    magic, generation, count, issued, expires = HEADER.unpack_from(data)
    require((magic, count) in ((LEGACY, 3), (MAGIC, len(APPS))) and generation >= max(3, floor),
            "incompatible or old catalogue")
    signed = HEADER.size + ENTRY.size * count
    offset = signed + 64
    require(offset < len(data), "truncated catalogue")
    key.verify(data[signed:offset], data[:signed])
    require(0 < issued <= now < expires, "catalogue not yet valid or expired")
    entries = []
    for i, (name, kind, arch, services, cap) in enumerate(APPS[:count]):
        row = ENTRY.unpack_from(data, 32 + i * ENTRY.size)
        version, size, digest = row[1], row[8], row[9]
        require(row[0] == name.ljust(16, b"\0") and version and
                row[2:8] == (kind, arch, 1, 1, services, DEPS[i]), "invalid app policy")
        require(0 < size <= cap and offset + size <= len(data), "invalid app length")
        blob = data[offset:offset + size]
        require(hashlib.sha256(blob).digest() == digest, "payload hash mismatch")
        if name == b"alc255":
            require(blob in PROFILES.values(), "unsupported audio profile")
        if name == b"hdafilter":
            require(filter_valid(blob), "invalid HDA driver instructions")
        entries.append((version, digest))
        offset += size
    require(offset == len(data), "trailing bytes")
    return generation, entries


def forward(old, new):
    require(new[0] > old[0], "generation did not increase")
    require(len(new[1]) >= len(old[1]), "missing package")
    for (a, digest), (b, other) in zip(old[1], new[1]):
        require(b > a or (b == a and digest == other), "downgrade or changed immutable version")


def check_url(url):
    u = urlsplit(url)
    require(u.scheme == "https" and u.hostname in HOSTS and u.port in (443, None)
            and u.username is None and u.password is None and not u.fragment, "unsafe release URL")


class GitHubRedirect(urllib.request.HTTPRedirectHandler):
    max_redirections = 4

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        check_url(newurl)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def fetch(tag):
    require(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}", tag), "invalid release tag")
    url = REPO + tag + "/native.cat"
    client = urllib.request.build_opener(
        GitHubRedirect(), urllib.request.HTTPSHandler(context=ssl.create_default_context()))
    with client.open(url, timeout=15) as response:
        check_url(response.geturl())
        require(response.status == 200, "release request failed")
        encoding = response.headers.get("Content-Encoding", "identity")
        require(encoding == "identity", "unexpected encoding")
        size = response.headers.get("Content-Length")
        if size is not None:
            require(PREFIX - ENTRY.size < int(size) <= LIMIT, "invalid release length")
        data = response.read(LIMIT + 1)
        require(len(data) <= LIMIT and (size is None or int(size) == len(data)), "incomplete download")
        return data


def local(path):
    with path.open("rb") as f:
        return f.read(LIMIT + 1)


def replace(path, data):
    # Same directory, then replace only after the full signed image validated.
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        tmp = Path(f.name)
        try:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
            f.close()
            os.replace(tmp, path)
        finally:
            tmp.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT, help="pinned public header from this build")
    commands = parser.add_subparsers(dest="cmd", required=True)
    owner = commands.add_parser("owner-init", help="create a Windows user DPAPI key and new public header")
    owner.add_argument("vault", type=Path)
    pin = commands.add_parser("pin", help="write a new public C header from a PEM public key")
    pin.add_argument("public", type=Path)
    pack = commands.add_parser("pack", help="sign with the release owner's Ed25519 key")
    keys = pack.add_mutually_exclusive_group(required=True)
    keys.add_argument("--key", type=Path, help="external offline PEM")
    keys.add_argument("--dpapi", type=Path, help="protected Windows user key")
    pack.add_argument("--profile", choices=PROFILES, default="quiet")
    pack.add_argument("--profile-version", type=int, default=1)
    pack.add_argument("--filter", type=Path, help="bounded HDA filter bytecode")
    pack.add_argument("--filter-version", type=int, default=1)
    pack.add_argument("--generation", type=int, required=True)
    pack.add_argument("--days", type=int, default=30)
    pack.add_argument("--counter", type=Path, required=True)
    pack.add_argument("--counter-version", type=int, required=True)
    get = commands.add_parser("fetch", help="fetch a named GitHub release over HTTPS")
    get.add_argument("tag")
    for cmd in (pack, get, commands.add_parser("verify")):
        cmd.add_argument("file", type=Path)
        cmd.add_argument("--minimum", type=int, default=3)
    args = parser.parse_args()
    if args.cmd == "owner-init":
        owner_create(args.vault, args.root)
        return
    if args.cmd == "pin":
        public = ser.load_pem_public_key(args.public.read_bytes())
        require(isinstance(public, Ed25519PublicKey), "expected Ed25519")
        require(not args.root.exists(), "refusing to overwrite an existing trust root")
        export_root(args.root, public)
        return
    root = read_root(args.root)
    now = int(time.time())
    if args.cmd == "pack":
        require(1 <= args.days <= 365 and args.generation >= 3, "invalid validity window or generation")
        key = owner_key(args.dpapi) if args.dpapi else ser.load_pem_private_key(args.key.read_bytes(), password=None)
        require(isinstance(key, Ed25519PrivateKey) and
                raw_key(key.public_key()) == raw_key(root), "wrong signing key")
        counter = local(args.counter).replace(b"\r\n", b"\n")
        require(counter.isascii() and b"\x00" not in counter, "expected ASCII C source")
        program = local(args.filter) if args.filter else FILTER
        require(filter_valid(program), "invalid filter program")
        data = build(key, args.generation, now - 300, now + args.days * 86400,
                     [(2, pinned_elapsed()), (args.counter_version, counter),
                      (args.profile_version, PROFILES[args.profile]), (args.filter_version, program)])
    elif args.cmd == "fetch":
        data = fetch(args.tag)
        now = int(time.time())
    else:
        data = local(args.file)
    require(args.minimum >= 1, "invalid generation floor")
    result = verify(data, root, now, args.minimum)
    expected = pinned_elapsed()
    require(result[1][0] == (2, hashlib.sha256(expected).digest()), "unapproved release executable")
    if args.cmd != "verify":
        if args.file.exists():
            old = local(args.file)
            # An expired package is still evidence of the last accepted versions.
            if old == data:
                print("Already verified, unchanged")
                return
            previous = verify(old, root, HEADER.unpack_from(old)[3])
            forward(previous, result)
        replace(args.file, data)
    print(f"Verified generation {result[0]}, " + ", ".join(
        f"{app[0].decode()} v{row[0]}" for app, row in zip(APPS, result[1])))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, InvalidSignature, OSError, struct.error) as exc:
        raise SystemExit(f"Catalogue rejected ({type(exc).__name__})") from None
