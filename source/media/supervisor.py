#!/usr/bin/env python3
"""Bounded Live smoke tests on Linux. Never detach a host driver."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import signal
import sys
import tempfile
import time

import wifi_check
from guest import Guest, MiB, digest, ovmf, variables

PCI = Path("/sys/bus/pci/devices")


def kvm():
    if os.uname().machine != "x86_64":
        return False
    try:
        with open("/dev/kvm","rb+",buffering=0):
            return True
    except OSError:
        return False


def radio(path, vfio=Path("/dev/vfio")):
    if not re.fullmatch(r"[0-9a-f]{4}:[0-9a-f]{2}:[01][0-9a-f]\.[0-7]", path.name):
        raise ValueError("Invalid PCI address")
    if (path/"class").read_text().strip() != "0x028000":
        raise ValueError("Expected a wireless network controller")
    group = path/"iommu_group"
    info = dict(pci=path.name, vendor=(path/"vendor").read_text().strip(),
                device=(path/"device").read_text().strip())
    if not group.is_symlink() or [p.name for p in (group/"devices").iterdir()] != [path.name]:
        return dict(info, blocked="missing or shared IOMMU group")
    number = group.resolve(strict=True).name
    methods = path/"reset_method"
    if not methods.exists() or methods.read_text().split()[:1] != ["flr"]:
        return dict(info, blocked="FLR is not the preferred reset")
    if not (path/"driver").is_symlink() or (path/"driver").resolve(strict=True).name != "vfio-pci":
        return dict(info, blocked="not assigned to vfio-pci")
    if not number.isdecimal() or not (vfio/number).is_char_device():
        return dict(info, blocked="no VFIO group device")
    return dict(info, group=number)


def inventory():
    controllers = []
    for path in sorted(PCI.glob("*")):
        try:
            if (path/"class").read_text().strip() == "0x028000":
                controllers.append(radio(path))
        except FileNotFoundError:
            continue  # Device removed during enumeration.
    return dict(kvm=kvm(), qemu=shutil.which("qemu-system-x86_64"),
                firmware=all(Path(p).is_file() for p in (ovmf, variables)), wireless=controllers)


def frame(g, name):
    # Compare the desktop above the taskbar so clock updates cannot pass the input check.
    g.screen(name)
    with (g.screens/(name+".ppm")).open("rb") as image:
        if image.readline()!=b"P6\n":
            raise ValueError("Expected PPM capture")
        width,height = map(int,image.readline().split())
        if height<=64 or image.readline()!=b"255\n":
            raise ValueError("Invalid PPM dimensions or depth")
        return image.read(width*(height-64)*3)


def exercise(g, save, scan, credentials, observe):
    observation = None
    g.menu()
    g.key("ret")
    g.desktop()
    save("keyboard")
    time.sleep(.7)
    before = frame(g,"before-move")
    g.call("human-monitor-command", **{"command-line":"mouse_move 120 70"})
    time.sleep(.7)
    if before == frame(g,"after-move"):
        raise RuntimeError("No display change after mouse input")
    save("mouse")
    g.key("f6", *(["tab"]*7))
    time.sleep(1)
    g.screen("settings")
    if scan:
        devices = g.call("query-pci")
        if not any(d["qdev_id"]=="test-radio" for bus in devices for d in bus["devices"]):
            raise RuntimeError("Assigned PCI function missing from guest")
        if observe:
            observation = wifi_check.observe(g,save,credentials,observe)
        elif credentials:
            wifi_check.reconnect(g,save,credentials)
        else:
            g.key("r")
            time.sleep(30)
            g.screen("scan")
            save("scan-captured")
    g.key("esc")
    g.shutdown()
    return observation


def timeout(*_):
    raise TimeoutError("Live test deadline exceeded")


def test(args):
    out = args.out.resolve()
    out.mkdir(mode=0o700)
    report = dict(state="running", stage="preflight", pci=args.wifi)
    def save(stage):
        report["stage"] = stage
        if stage in ("connected","disconnected","reconnected","recovered"):
            report.setdefault("wifi",[]).append(stage)
        tmp = out/"status.tmp"
        tmp.write_text(json.dumps(report)+"\n")
        tmp.replace(out/"status.json")
    save("preflight")
    signal.signal(signal.SIGTERM, timeout)
    signal.signal(signal.SIGALRM, timeout)
    signal.alarm(args.timeout)
    try:
        if not __debug__:
            raise RuntimeError("Media tests require Python assertions")
        if args.wifi:
            if Path(args.wifi).name != args.wifi:
                raise ValueError("Invalid PCI address")
            device = radio(PCI/args.wifi)
            if "blocked" in device:
                raise ValueError(device["blocked"])
        accel = ("kvm" if kvm() else "tcg") if args.accel=="auto" else args.accel
        report["accel"] = accel
        if not args.iso.is_file():
            raise ValueError("ISO must be a regular file")
        with tempfile.TemporaryDirectory(dir=out) as work:
            root = Path(work)
            media = root/"live.iso"
            shutil.copyfile(args.iso,media)
            report["sha256"] = digest(media).hex()
            if report["sha256"] != args.sha256.lower():
                raise ValueError("ISO digest mismatch")
            if "," in str(root):
                raise ValueError("QEMU drive paths cannot contain commas")
            credentials = wifi_check.profile(sys.stdin.buffer) if args.wifi_reconnect or args.wifi_observe else None
            disk = root/"scratch.img"
            with disk.open("xb") as f:
                f.truncate(192*MiB)
            initial = digest(disk)
            save("boot")
            try:
                with (out/"qemu.log").open("w") as log, Guest(
                    root,disk,"live",media,screens=out,accel=accel,wifi=args.wifi,
                    capture="ppm",log=log
                ) as guest:
                    result = exercise(guest,save,bool(args.wifi),credentials,args.wifi_observe)
                    if result:
                        report["observation"],report["loss_seconds"],report["connected_samples"] = result
                        report["window_seconds"] = args.wifi_observe
            finally:
                if (root/"live.log").exists():
                    (root/"live.log").replace(out/"serial.log")
            if digest(disk)!=initial:
                raise RuntimeError("Live modified scratch storage")
        report["state"]="inconclusive" if result and result[0]!="recovered" else "passed"
        save("shutdown")
    except (Exception,KeyboardInterrupt) as exc:
        report.update(state="failed", error=str(exc) or type(exc).__name__)
        save(report["stage"])
    finally:
        signal.alarm(0)
    print(json.dumps(report))
    return {"passed":0,"failed":1,"inconclusive":2}[report["state"]]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    cmds = parser.add_subparsers(dest="action",required=True)
    cmds.add_parser("detect")
    run = cmds.add_parser("test")
    run.add_argument("iso",type=Path)
    run.add_argument("--sha256",required=True)
    run.add_argument("--accel",choices=["auto","tcg","kvm"],default="auto")
    run.add_argument("--wifi",metavar="PCI")
    mode = run.add_mutually_exclusive_group()
    mode.add_argument("--wifi-observe",type=int,metavar="SECONDS",
                      help="Join once and watch for at least 45 seconds of link loss and automatic recovery")
    mode.add_argument("--wifi-reconnect",action="store_true",
                     help="Test two WPA2 joins separated by a disconnect using a profile on stdin")
    run.add_argument("--timeout",type=int,default=110)
    run.add_argument("--out",type=Path,required=True)
    for name in ("status","logs"):
        cmds.add_parser(name).add_argument("out",type=Path)
    args=parser.parse_args()
    if args.action=="detect":
        print(json.dumps(inventory()))
    elif args.action=="test":
        if args.wifi_observe is not None and not 45<args.wifi_observe<args.timeout:
            parser.error("Observation must exceed 45 seconds and fit within --timeout")
        if (args.wifi_reconnect or args.wifi_observe) and not args.wifi:
            parser.error("Wi-Fi checks require --wifi PCI")
        if not 1<=args.timeout<=600:
            parser.error("Timeout must be 1..600 seconds")
        return test(args)
    elif args.action=="status":
        print((args.out/"status.json").read_text(),end="")
    else:
        for name in ("serial.log","qemu.log"):
            if (args.out/name).exists():
                print((args.out/name).read_text(errors="replace"))


if __name__=="__main__":
    raise SystemExit(main())
