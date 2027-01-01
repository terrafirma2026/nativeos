#!/usr/bin/env python3
"""Exercise the real ISO's Debug entry through a second, isolated VM."""
import argparse
from pathlib import Path
import tempfile
import time

from guest import Guest, MiB, digest


def check(root, iso, screens, firmware, i686, minimal, shutdown):
    disk=root/"canary.img"
    with disk.open("xb") as f:
        f.write(b"NativeOS Debug must leave this disk unchanged")
        f.truncate(96*MiB)
    before=digest(disk)
    with Guest(root,disk,"debug",iso,minimal=minimal,screens=screens,firmware=firmware,i686=i686) as g:
        g.menu()
        g.screen("menu")
        g.key("down","ret")
        if minimal:
            g.call("device_del",id="keyboard")
        target = "i386" if i686 else "x86_64"
        g.expect("NativeOS Debug guest qemu-system-"+target,90)
        if "No local display" not in g.serial.read_text(errors="replace"):
            # The Debug host must pass the active framebuffer size to QEMU.
            with (g.screens/"menu.png").open("rb") as png:
                png.seek(16)
                width=int.from_bytes(png.read(4),"big")
                height=int.from_bytes(png.read(4),"big")
            g.expect(f"xres={width},yres={height},",5)
        g.expect("NativeOS i686" if i686 else "NativeOS x86-64",200)
        g.expect("Desktop ready",60)
        # Allow the outer framebuffer to finish painting before capturing it.
        if shutdown or screens:
            time.sleep(25 if shutdown else 3)
            g.screen("debug-desktop")
        if shutdown:
            shutdown_from_desktop(g)
        log=g.serial.read_text(errors="replace")
        for event in ("lease of ", "Ethernet online", "USB keyboard ready", "USB mouse ready"):
            if event in log:
                print("Host DHCP" if event=="lease of " else event)
    assert digest(disk)==before
    print("PASS Debug desktop and unchanged disk" + (", keyboard shutdown" if shutdown else ""))


def shutdown_from_desktop(g):
    g.key("meta_l")
    time.sleep(5)
    g.screen("debug-start")
    for key in ("end","ret","right","ret"):
        g.key(key)
        time.sleep(1)
    g.expect("NativeOS Debug stopped",60)
    assert g.q.wait(timeout=15)==0


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("iso",type=Path)
    parser.add_argument("--screens",type=Path)
    parser.add_argument("--firmware",choices=("bios","efi32","efi64"),default="efi64")
    parser.add_argument("--i686",action="store_true",help="Use a 32-bit-only processor")
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument("--minimal",action="store_true",help="No host NIC or mouse, disconnect keyboard after selecting Debug")
    mode.add_argument("--shutdown",action="store_true",help="Also exercise keyboard shutdown")
    args=parser.parse_args()
    if args.i686 and args.firmware=="efi64":
        parser.error("i686 needs --firmware bios or efi32")
    if args.screens:
        args.screens.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp),args.iso.resolve(strict=True),args.screens,args.firmware,args.i686,args.minimal,args.shutdown)
