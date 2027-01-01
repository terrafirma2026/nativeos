#!/usr/bin/env python3
"""Prepare, sign and verify a portable NativeOS system update."""

import argparse
from hashlib import sha256
from pathlib import Path
import sys

from cryptography.exceptions import InvalidSignature

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "packages"))
from catalog import ROOT, owner_key, read_root, replace, require

from partition.release import ARCHES, HEADER, message, unpack


def verify(folder, manifest, public):
    generation, _ = unpack(folder, manifest)
    public.verify(manifest[HEADER.size:], manifest[:HEADER.size])
    return generation


def main():
    p = argparse.ArgumentParser(description=__doc__)
    actions = p.add_subparsers(dest="action", required=True)
    for action in ("prepare", "sign", "attach", "verify"):
        q = actions.add_parser(action)
        q.add_argument("folder", type=Path)
        if action in ("prepare", "sign"):
            q.add_argument("--generation", required=True, type=int)
        if action == "sign":
            q.add_argument("--vault", type=Path, required=True)
        if action == "attach":
            q.add_argument("message", type=Path)
            q.add_argument("signature", type=Path)
        q.add_argument("path", type=Path)
    a = p.parse_args()
    image = a.folder
    inputs = {image/f"native-{arch}.elf" for arch in ARCHES}
    require(a.path.resolve() not in {f.resolve() for f in inputs}, "choose a separate output path")
    if a.action == "prepare":
        data = message(image, a.generation)
        replace(a.path, data)
        print("Ready for detached Ed25519 signing", sha256(data).hexdigest())
        return
    if a.action == "sign":
        data = message(image, a.generation)
        manifest = data + owner_key(a.vault).sign(data)
    elif a.action == "attach":
        require(a.message.stat().st_size == HEADER.size and a.signature.stat().st_size == 64,
                "expected 272-byte message and 64-byte signature")
        manifest = a.message.read_bytes() + a.signature.read_bytes()
    else:
        require(a.path.stat().st_size == HEADER.size + 64, "invalid manifest size")
        manifest = a.path.read_bytes()
    generation = verify(image, manifest, read_root(ROOT))
    if a.action != "verify":
        inputs = {x.resolve() for x in vars(a).values() if isinstance(x, Path) and x is not a.path}
        require(a.path.resolve() not in inputs, "choose a separate output path")
        replace(a.path, manifest)
    print(f"Verified NativeOS system generation {generation}")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, InvalidSignature) as exc:
        raise SystemExit(f"Update rejected. {str(exc) or 'Signature verification failed.'}") from None
