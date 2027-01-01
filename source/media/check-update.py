#!/usr/bin/env python3
"""Exercise a signed Limine release against a separate development ISO."""
import os
from pathlib import Path
from tempfile import TemporaryDirectory

from check import Guest, PreparedDisk, iso, run


def check(root):
    dev = Path(os.environ["NATIVE_BASE_ISO"]).resolve(strict=True)
    assert dev != iso
    target = PreparedDisk(root)
    disk, vol = target.disk, target.volume

    def read(path):
        return run("mtype", "-i", vol, "::" + path)

    def action(key, word, image=iso, cancel=False):
        with Guest(root, disk, word, image) as g:
            g.maintenance()
            g.key(key)
            g.expect("Select an installation")
            g.key("1")
            g.expect("Type "+word)
            if cancel:
                g.key("esc")
                g.expect("Cancelled.")
            else:
                g.key(*word.lower())
                g.expect(word.capitalize()+" verified", 60)

    def desktop():
        with Guest(root, disk, "installed") as g:
            g.desktop()
            g.shutdown()
        assert read("workspace/keep.txt") == b"persistent"

    with Guest(root, disk, "development", dev) as g:
        g.select_install()
        g.key(*"install")
        g.expect("Install verified", 60)
    keep = root/"keep.txt"
    keep.write_bytes(b"persistent")
    run("mcopy","-i",vol,keep,"::workspace/")
    original = read("boot/limine.conf")
    config = "boot/limine/limine.conf"
    action("a", "UPDATE", cancel=True)
    action("a", "UPDATE")
    first = read(config)
    assert first.startswith(b"# NativeOS A\n") and b"Original NativeOS" in first
    desktop()
    with Guest(root, disk, "replay") as g:
        g.maintenance()
        g.key("a")
        g.expect("No eligible installed volume")
    if os.environ.get("NATIVE_NEXT_ISO"):
        action("a", "UPDATE", Path(os.environ["NATIVE_NEXT_ISO"]).resolve(strict=True))
        assert read(config).startswith(b"# NativeOS B\n")
        desktop()
        action("r", "ROLLBACK")
        assert read(config) == first
        desktop()
    action("r", "ROLLBACK")
    assert read(config) == read("boot/limine.conf") == original
    desktop()
    target.verify()
    print("PASS cancellation, paired update, replay refusal, rollback, workspace and neighbour")


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(folder))
