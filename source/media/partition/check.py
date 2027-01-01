#!/usr/bin/env python3
"""Offline proof using disposable sparse files. No block devices or mount commands."""

import contextlib
import copy
from hashlib import sha256
from io import StringIO
import json
import os
from pathlib import Path
import stat
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest.mock import patch

import resize as r


def digest(path):
    with path.open("rb") as f:
        h = sha256()
        for b in iter(lambda: f.read(r.MIB), b""):
            h.update(b)
    return h.digest()


def rejected(call):
    try:
        call()
    except r.Refused:
        return
    raise AssertionError("Expected refusal")


def guards():
    # Synthetic lsblk, sysfs and kernel state only.
    disk = dict(type="disk", path="/dev/sda", size=200 * r.MIB, ro=False, rm=False,
                tran="sata", serial="fake", wwn=None, mountpoints=[None],
                **{"maj:min": "8:0", "log-sec": 512})
    part = dict(type="part", path="/dev/sda1", size=160 * r.MIB, ro=False,
                mountpoints=[None], **{"maj:min": "8:1"})
    disk["children"] = [part]
    system = {"diskseq": "19", "partition": "1", "start": "2048", "boot_id": "fake",
              "swaps": "header\n"}

    def fake_stat(path):
        return SimpleNamespace(st_mode=stat.S_IFBLK, st_rdev=os.makedev(8, int(path == part["path"])))

    def check():
        return r.hardware("/dev/sda", 1)

    with patch.object(r, "tool", lambda *_: json.dumps(dict(blockdevices=[disk]))), \
            patch.object(Path, "read_text", lambda self: system[self.name]), \
            patch.object(Path, "iterdir", return_value=[]), \
            patch.object(os, "lstat", fake_stat), patch.object(os.path, "realpath", lambda x: x):
        assert check()[1] == {1: (2048, 160 * 2048, "/dev/sda1")}
        with patch.dict(disk, {"log-sec": 4096}):
            assert check()[1] == {1: (256, 160 * 256, "/dev/sda1")}
        for obj, attrs in [(disk, {"tran": "usb"}), (disk, {"log-sec": 520}),
                           (disk, {"rm": True}), (disk, {"ro": True}), (part, {"ro": True}),
                           (part, {"mountpoints": ["/"]}), (part, {"mountpoints": ["/cdrom"]}),
                           (part, {"children": [{"type": "crypt"}]}),
                           (system, {"swaps": "header\n/dev/sda1 partition 1 0 -2\n"})]:
            with patch.dict(obj, attrs):
                rejected(check)
        with patch.object(Path, "iterdir", return_value=["holder"]):
            rejected(check)
    for kind in ("BitLocker", "crypto_LUKS", "LVM2_member", "linux_raid_member", "vfat"):
        with patch.object(r, "tool", return_value=f"TYPE={kind}\nUUID=abc\n"):
            rejected(lambda: r.filesystem("simulation"))
    print("PASS offline device, mount, swap, holder and filesystem guards")


def test(kind, folder):
    disk = folder / "whole.img"
    file = folder / "preview.json"
    fs = folder / "partition.img"
    text = folder / "payload"
    text.write_bytes(b"native-proof\n" * 1600)
    canary = b"unrelated-data" * 200
    for name, size in [(disk, 200), (fs, 160)]:
        with name.open("xb") as f:
            f.truncate(size * r.MIB)
    r.tool("sgdisk", "-o", "-n", "1:2048:+160M", "-c", "1:keep this name",
           "-t", "1:" + r.TYPES[kind], "-n", "2:0:+8M", "-t", "2:0700", disk)
    if kind == "ext4":
        r.tool("mkfs.ext4", "-q", "-F", fs)
        r.tool("debugfs", "-w", "-R", f"write {text} proof", fs)
    else:
        r.tool("mkntfs", "-FQ", "-s", 512, fs)
        r.tool("ntfscp", fs, text, "/proof")
    with disk.open("r+b") as f:
        f.seek(161 * r.MIB)
        f.write(canary)

    def simulated_kernel(path, number):
        # The filesystem file stands in for a partition node. Only the mock
        # creates a shorter view after the real partition editor completes.
        assert path == str(disk) and number == 1
        table = r.gpt(disk, disk.stat().st_size, 1, 512)[0]
        if table[1][1] == 96 * 2048:
            os.truncate(fs, 96 * r.MIB)
        return (dict(path=path, sector=512, size=disk.stat().st_size, serial="dummy", wwn=None, diskseq=19),
                {k: (a, n, str(fs if k == 1 else "other")) for k, (a, n) in table.items()})

    original_tool = r.tool

    def tools(*args, **kwargs):
        if args[0] == "udevadm":
            return ""
        return original_tool(*args, **kwargs)

    with patch.object(r, "hardware", simulated_kernel), patch.object(r, "tool", tools), \
            patch.object(r, "disk_path", lambda path: path):
        before = digest(disk), digest(fs)
        p = r.plan(str(disk), 1, 64)
        r.save(file, p)
        r.apply(p, file, lambda _: False)
        assert before == (digest(disk), digest(fs))
        assert not file.with_name("preview.json.backup").exists()
        invalid = copy.deepcopy(p)
        invalid["diskseq"] += 1
        rejected(lambda: r.apply(invalid, file, bool))
        rejected(lambda: r.plan(str(disk), 1, 159))
        with disk.open("r+b", buffering=0) as f:
            f.seek(-512, os.SEEK_END)
            marker = f.read(1)
            f.seek(-512, os.SEEK_END)
            f.write(b"!")
            rejected(lambda: r.apply(p, file, bool))
            f.seek(-512, os.SEEK_END)
            f.write(marker)
        assert before == (digest(disk), digest(fs))
        if kind == "ntfs":
            def hibernating(*args, **kwargs):
                return "HIBERFIL.sys\n" if args[0] == "ntfsls" else tools(*args, **kwargs)
            with patch.object(r, "tool", hibernating):
                rejected(lambda: r.plan(str(disk), 1, 64))
        with patch.object(r, "plan", side_effect=[p, invalid]):
            rejected(lambda: r.apply(p, file, bool))
            assert not file.with_name("preview.json.backup").exists()
        with patch.object(r, "shrink", side_effect=r.Refused("interrupted")):
            rejected(lambda: r.apply(p, folder / "stalled", bool))
            assert before == (digest(disk), digest(fs))
        r.apply(p, file, bool)
        proof = file.with_name("preview.json.backup")
        assert (proof / "gpt.bin").is_file() and (proof / "verified.json").is_file()
        assert "No problems found" in r.tool("sgdisk", "--verify", disk)
        table = r.gpt(disk, disk.stat().st_size, 1, 512)[0]
        assert table == {1: (2048, 96 * 2048), 2: (161 * 2048, 8 * 2048)}
        assert r.read(disk, 161 * r.MIB, len(canary)) == canary
        if kind == "ext4":
            body = r.tool("debugfs", "-R", "cat proof", fs).encode()
        else:
            body = r.tool("ntfscat", "-f", fs, "/proof").encode()
        assert body == text.read_bytes()
        assert r.filesystem(fs) == (kind, p["fsuuid"])
        rejected(lambda: r.apply(p, file, bool))


if __name__ == "__main__":
    guards()
    for fmt in ("ext4", "ntfs"):
        with TemporaryDirectory() as d, contextlib.redirect_stdout(StringIO()):
            test(fmt, Path(d))
        print("PASS", fmt, "preflight, cancel, stale identity, corrupt GPT, interrupted resize, "
              "shrink, GPT readback, data and neighbor preservation")
