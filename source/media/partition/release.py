"""One update record covers both CPU payloads in a fixed order."""
from hashlib import blake2b
from struct import Struct

ARCHES = ("ia-32", "x86-64")
HEADER = Struct("<8sII64sI64s124x")
MAGIC = b"NUPD02\r\n"
CAP = 8 * 1024 * 1024


def message(folder, generation):
    if not 1 <= generation <= 0xffffffff:
        raise ValueError("Invalid release generation.")
    fields = []
    for bits, arch in enumerate(ARCHES, 1):
        with (folder / f"native-{arch}.elf").open("rb") as f:
            data = f.read(CAP + 1)
        if not 512 <= len(data) <= CAP or data[:6] != b"\x7fELF"+bytes([bits, 1]) or \
                int.from_bytes(data[18:20], "little") != (3 if bits == 1 else 62):
            raise ValueError(f"Expected a {arch} desktop.")
        fields.extend((len(data), blake2b(data).digest()))
    return HEADER.pack(MAGIC, generation, *fields)


def unpack(folder, manifest):
    if len(manifest) != HEADER.size + 64:
        raise ValueError("Invalid update record length.")
    _, gen, _, first, _, second = HEADER.unpack_from(manifest)
    if manifest[:HEADER.size] != message(folder, gen):
        raise ValueError("Update payload differs from release.")
    return gen, (first.hex(), second.hex())
