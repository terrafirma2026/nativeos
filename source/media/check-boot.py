#!/usr/bin/env python3
"""Exercise the actual OVMF trust boundary and a second, test-only EFI loader."""
import os
from pathlib import Path
import shutil
import tempfile
import time
from check import Guest, MiB, iso, run


def exercise(root):
    disk = root / "boot.img"
    with disk.open("xb") as f:
        f.truncate(192*MiB)
    if os.environ.get("NATIVE_TEST_SECURE") == "1":
        with Guest(root, disk, "unsigned") as g:
            g.expect("Access Denied")
        print("PASS firmware declined unsigned ISO")
        return
    # This partition contains only our test application at the conventional
    # Windows path. No Windows executable or production keys are necessary.
    run("sgdisk", "-o", "-n", "1:2048:+96M", "-t", "1:EF00", str(disk))
    volume = root / "fixture.fat"
    with volume.open("xb") as f:
        f.truncate(96*MiB)
    run("mkfs.fat", "-F32", "-n", "FIXTURE", str(volume))
    run("mmd", "-i", str(volume), "::EFI", "::EFI/Microsoft", "::EFI/Microsoft/Boot")
    run("mcopy", "-i", str(volume), os.environ["TEST_LOADER"], "::EFI/Microsoft/Boot/bootmgfw.efi")
    with disk.open("r+b") as dst, volume.open("rb") as src:
        dst.seek(MiB)
        shutil.copyfileobj(src, dst)
    with Guest(root, disk, "setup") as g:
        g.maintenance()
        g.expect("Back up your files")
        time.sleep(.65)
        g.screen("maintenance")
        g.key("d")
        g.expect("Attached drives")
        g.key("1")
        g.expect("Storage options")
        g.key("k")
        g.expect("Choose space")
        time.sleep(.65)
        g.screen("space")
        g.key("1","6","4","ret")
        g.expect("Type INSTALL")
        time.sleep(.65)
        g.screen("review")
        g.key(*"install")
        g.expect("Install verified", timeout=60)
        time.sleep(.65)
        g.screen("saved")
        g.key("b")
        g.expect("Type BOOT")
        g.key(*"boot")
        g.expect("UEFI entry verified")
        time.sleep(.65)
        g.screen("complete")
    shutil.copyfile(root/"setup.fd", root/"installed.fd")
    with Guest(root, disk, "installed", reuse_vars=True) as g:
        g.expect("starting Boot", 45)
        time.sleep(1)
        g.key("down")
        g.screen("choice")
        g.key("ret")
        g.expect("NativeOS loader fixture ran")
    with Guest(root, disk, "installed", reuse_vars=True) as g:
        g.desktop()
        g.shutdown()
    print("PASS installed Limine menu, secondary EFI loader, NativeOS desktop and shutdown")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        exercise(Path(folder))
