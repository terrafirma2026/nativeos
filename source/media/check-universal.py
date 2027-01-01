"""Boot read-only optical and USB media with disposable OVMF variable stores."""
import concurrent.futures
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

ISO = Path(sys.argv[1]).resolve()
CASES = [f"{fw}-{bits}-{medium}" for fw, bits in (
    ("bios", 32), ("bios", 64), ("efi32", 32), ("efi32", 64), ("efi64", 64)
) for medium in ("cd", "usb")] + ["bios-64-virtio", "bios-32-p3", "efi64-64-ps2", "efi32-32-ps2"] + [
    f"bios-{n}-{kind}" for n in (32, 64) for kind in ("ps2", "keyboard", "mouse", "hotplug", "devices", "ntfs")
]


INSTALL = ["bios-32-sata", "bios-32-nvme", "efi32-32-sata", "efi32-64-nvme", "bios-64-sata", "efi64-64-nvme", "efi64-64-sata",
           "bios-64-shared", "efi32-64-shared", "efi64-64-shared",
           "bios-64-wide", "efi32-64-wide", "efi64-64-wide", "bios-64-mbr", "bios-32-mbr",
           "bios-32-erase", "efi64-64-erase4k", "efi64-64-custom"]


def boot(name, disk=None, stage="live", stick=None):
    firmware, bits, medium = name.split("-")
    old = medium == "p3"
    cpu = "pentium3" if old else "qemu" + bits
    if stick:
        cpu += ",+mtrr"
    out = ISO.parent / "iso-tests" / name
    out.mkdir(parents=True, exist_ok=True)
    log = out / (stage + ".txt" if disk else "boot.txt")
    log.write_text("")
    vga = "xres=1024,yres=768" if old else "xres=1920,yres=1080,vgamem_mb=32"
    # Remove the emulated legacy controller entirely for USB-only tests.
    machine = "q35,i8042=off" if medium in ("cd", "usb") else "q35"
    cmd = ["qemu-system-x86_64", "-machine", machine, "-accel", "tcg", "-cpu", cpu,
           "-smp", "1" if old else "2", "-m", "512M", "-no-reboot", "-display", "none",
           "-debugcon", f"file:{log}", "-qmp", "stdio",
           "-vga", "none", "-device", "VGA,edid=on," + vga]
    if medium == "virtio":
        cmd[-1] = "virtio-vga,xres=1920,yres=1080"
    if stick:
        # Cover both PCI IDs on each CPU using the two existing DHCP boots.
        disable_legacy = "off" if medium == "ntfs" else "on"
        cmd += ["-netdev", "user,id=lan,restrict=on", "-device",
                f"virtio-net-pci,netdev=lan,disable-modern=off,disable-legacy={disable_legacy}"]
    else:
        cmd += ["-nic", "none"]
    if not disk and medium not in ("ps2", "p3"):
        cmd += ["-device", "qemu-xhci,id=hid"]
        if medium == "hotplug":
            # Leave host zero idle. Exercise the second dedicated route and
            # two hosts sharing the third route on both PC architectures.
            for bus in ("keys", "peer", "pointer"):
                cmd += ["-device", f"qemu-xhci,id={bus}"]
        if medium not in ("mouse", "hotplug"):
            cmd += ["-device", "usb-kbd,bus=hid.0"]
        if medium not in ("keyboard", "hotplug"):
            cmd += ["-device", "usb-mouse,bus=hid.0"]
    if stick:
        cmd += ["-drive", f"if=none,id=stick,format=raw,file={stick}",
                "-device", "usb-storage,bus=hid.0,drive=stick",
                "-audiodev", "none,id=sound", "-device", "usb-audio,bus=hid.0,audiodev=sound",
                "-device", "intel-hda", "-device", "hda-duplex,audiodev=sound"]
    if firmware != "bios":
        prefix = "OVMF32" if firmware == "efi32" else "OVMF"
        base = os.getenv(prefix, "/usr/share/OVMF/" + prefix)
        var = out / "vars.fd"
        if stage in ("live", "install"):
            shutil.copyfile(base + "_VARS_4M.fd", var)
        cmd += ["-drive", "if=pflash,format=raw,unit=0,readonly=on,file=" + base + "_CODE_4M.fd",
                "-drive", f"if=pflash,format=raw,unit=1,file={var}"]
    if disk:
        serial = disk.parent / "serial"
        device = "nvme,serial=sample" if medium in ("nvme","wide","erase4k") else "ide-hd,bus=ide.0"
        if medium in ("wide","erase4k"):
            device += ",logical_block_size=4096,physical_block_size=4096"
        cmd += ["-drive", f"if=none,id=t,format=raw,file={disk}",
                "-device", device + ",drive=t,bootindex=2", "-serial", f"file:{serial}"]
        if stage == "install":
            cmd += ["-drive", f"if=none,id=i,media=cdrom,format=raw,readonly=on,file={ISO}",
                    "-device", "ide-cd,bus=ide.1,drive=i,bootindex=1"]
    elif medium == "usb":
        cmd += ["-device", "qemu-xhci,id=x", "-drive", f"if=none,format=raw,readonly=on,file={ISO},id=iso",
                "-device", "usb-storage,bus=x.0,drive=iso,bootindex=1"]
    else:
        cmd += ["-cdrom", str(ISO), "-boot", "d"]

    with (out / "stderr").open("w") as err, subprocess.Popen(
            cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err, text=True) as vm:
        def call(op, **args):
            vm.stdin.write(json.dumps(dict(execute=op, arguments=args)) + "\n")
            vm.stdin.flush()
            for line in vm.stdout:
                reply = json.loads(line)
                if "error" in reply:
                    raise RuntimeError(reply)
                if "return" in reply:
                    return reply["return"]
            raise RuntimeError("VM stopped")

        def frame(index, action=None):
            if action:
                call("human-monitor-command", **{"command-line": action})
            time.sleep(.8)
            path = out / f"{index}.png"
            call("screendump", filename=str(path), format="png")
            with Image.open(path) as im:
                return im.convert("RGB")

        def changed(a, b, area=None):
            d = ImageChops.difference(a, b)
            if area:
                d = d.crop(area)
            return d.width * d.height - d.convert("L").histogram()[0]

        def keys(*sequence):
            for key in sequence:
                call("human-monitor-command", **{"command-line": f"sendkey {key} 60"})
                time.sleep(.2)

        def expect(prompt):
            for _ in range(100 if stick else 450):
                output = (serial if disk and not stick else log).read_text(errors="replace")
                if prompt in output:
                    return
                if vm.poll() is not None or "Stopped." in output or "No eligible" in output:
                    break
                time.sleep(.2)
            frame("failure")
            raise RuntimeError(prompt + " missing " + output[-500:])

        try:
            call("qmp_capabilities")
            if stage == "install":
                if firmware != "bios":
                    expect("starting Boot")
                time.sleep(2)
                keys("down", "down", "ret")
                expect("Install and maintenance")
                frame("maintenance")
                erase = medium in ("erase", "erase4k", "custom")
                keys("d")
                expect("Attached drives")
                keys("1")
                expect("[f] Erase drive")
                keys("f" if erase else "k")
                if not erase:
                    expect("Choose space")
                    keys("1")
                expect("Size in MiB")
                frame("size")
                if medium == "mbr" or medium == "custom":
                    keys("6", "4", "ret")
                else:
                    keys("a" if erase else "ret")
                if medium == "mbr":
                    expect("Type BOOT")
                    keys(*"boot")
                    expect("Type SHRINK")
                    keys(*"shrink")
                word = "ERASE" if erase else "INSTALL"
                expect("Type " + word)
                if len(frame("review").getcolors(8) or []) in (1, 2):
                    raise RuntimeError("Blank installation screen")
                keys(*word.lower())
                expect("BIOS installation complete" if firmware == "bios" else "Install verified")
                frame("installed")
                return
            for _ in range(450):
                output = log.read_text(errors="replace")
                if "Desktop ready" in output or vm.poll() is not None:
                    break
                time.sleep(.1)
            arch = "i686" if bits == "32" else "x86-64"
            if "Desktop ready" not in output or f"NativeOS {arch}" not in output:
                raise RuntimeError("boot failed " + output)
            time.sleep(2)
            if disk:
                if name == "bios-32-nvme":
                    if stage == "save":
                        before = frame("default")
                        keys("f5", "down", "minus", "esc")
                        after = frame("scaled")
                        assert changed(before, after, (0, 0, 100, 400)) > 500
                    else:
                        restored = frame("restored")
                        with Image.open(out / "scaled.png") as saved:
                            assert not changed(saved, restored, (0, 0, 100, 400))
                        print("PASS i686 installed desktop scale after reboot", flush=True)
                keys("f7")
                time.sleep(.7)
                if stage == "save":
                    keys(*"native", "ctrl-s", "ret")
                else:
                    # Launchers, catalogue and resize backups change the Home row order.
                    keys("ctrl-o", "ctrl-l", "slash", *"workspace", "slash", *"documents",
                         "ret", "home", "ret", "end", "x", "ctrl-s")
                time.sleep(1)
                frame(stage)
                if medium in ("nvme", "sata"):
                    # Drain the real queues via Start. A guest reset or a
                    # triple fault also exits QEMU with -no-reboot.
                    keys("ctrl-esc", "end", "ret", "right", "ret")
                    vm.wait(timeout=15)
                    events = [json.loads(line) for line in vm.stdout]
                    if not any(e.get("event") == "SHUTDOWN" and
                               e["data"].get("reason") == "guest-shutdown" for e in events):
                        raise RuntimeError(f"Guest did not power off cleanly {events}")
                return
            if medium == "virtio":
                expect("VirtIO GPU frame")
            if medium == "hotplug":
                for device, bus in (("kbd", "keys.0"), ("mouse", "pointer.0")):
                    call("device_add", driver="usb-" + device, bus=bus, id=device)
                time.sleep(2)
            if stick:
                for event in ("USB storage mounted", "USB audio ready", "Ethernet online"):
                    expect(event)
            output = log.read_text(errors="replace")
            for role in ("keyboard", "mouse"):
                expected = medium in ("cd", "usb", "hotplug", "devices", "ntfs", "virtio", role)
                if expected != (f"USB {role} ready" in output):
                    raise RuntimeError(f"unexpected USB {role} binding")
            desktop = frame(0)
            tasks = frame(1, "sendkey f4 70")
            editor = frame(2, "sendkey f7 70")
            typed = frame(3, "sendkey a 70")
            moved = frame(4, "mouse_move 60 20")
            # Sample the edit line and cursor separately from the tray and live metrics.
            x = min(304, editor.width - 810 - 1)
            if changed(desktop, tasks) < 50000 or changed(tasks, editor) < 50000:
                raise RuntimeError("window shortcuts")
            if changed(editor, typed, (x + 12, 212, x + 58, 258)) < 5:
                raise RuntimeError("editor text")
            cx, cy = moved.width // 2, moved.height // 2
            if changed(typed, moved, (cx-180, cy-100, cx+180, cy+100)) < 15:
                raise RuntimeError("mouse movement")
            if medium == "hotplug":
                for device in ("kbd", "mouse"):
                    call("device_del", id=device)
                time.sleep(1)
                before = frame(5)
                after = frame(6, "sendkey b 70")
                pointer = frame(7, "mouse_move -50 -10")
                if changed(before, after, (x+12, 212, x+68, 258)) < 5:
                    raise RuntimeError("PS/2 keyboard after USB detach")
                if changed(after, pointer, (cx-250, cy-150, cx+250, cy+150)) < 15:
                    raise RuntimeError("PS/2 mouse after USB detach")
            print(name, "PASS", flush=True)
        finally:
            if vm.poll() is None:
                vm.kill()


def mbr_fixture(disk, ntfs):
    mib = 1024*1024
    fs, proof = disk.parent/"volume", disk.parent/"proof"
    proof.write_bytes(b"keep existing data")
    with fs.open("xb") as f:
        f.truncate(160*mib)
    if ntfs:
        subprocess.run(["mkntfs","-FQ","-s","512",fs], check=True, capture_output=True)
        subprocess.run(["ntfscp",fs,proof,"/proof"],check=True)
    else:
        subprocess.run(["mkfs.ext4","-q","-F",fs],check=True)
        subprocess.run(["debugfs","-w","-R",f"write {proof} proof",fs],check=True,capture_output=True)
    with disk.open("w+b") as f:
        f.truncate(169*mib)
        f.seek(mib)
        with fs.open("rb") as src:
            shutil.copyfileobj(src,f)
        f.write(b"preserve me")
    script = f"label: dos\nlabel-id: 0x12ed34ab\nstart=2048,size=327680,type={7 if ntfs else 83},bootable\nstart=329728,size=16384,type=7\n"
    subprocess.run(["sfdisk","--wipe","never","--wipe-partitions","never",disk],input=script,text=True,
                   check=True,capture_output=True)
    with disk.open("r+b") as f:
        f.write(b"previous boot code")
        f.seek(0)
        return f.read(512)


def check_mbr(disk, before, ntfs):
    mib = 1024*1024
    fs = disk.parent/"shorter"
    with disk.open("rb") as f:
        b = f.read(512)
        assert b[440:451] == before[440:451] and b[454:458] == before[454:458]
        assert b[458:462] == (96*2048).to_bytes(4,"little") and b[462:478] == before[462:478]
        assert b[482] == 0xef and b[486:490] == (97*2048).to_bytes(4,"little")
        f.seek(mib)
        with fs.open("wb") as dst:
            for _ in range(96):
                dst.write(f.read(mib))
        f.seek(161*mib)
        assert f.read(11) == b"preserve me"
    read = ["ntfscat","-f",fs,"/proof"] if ntfs else ["debugfs","-R","cat proof",fs]
    assert subprocess.check_output(read) == b"keep existing data"
    vol = f"{disk}@@{97*mib}"
    assert subprocess.check_output(["mtype","-i",vol,"::boot/original.mbr"]) == before
    if ntfs:
        assert b"partition: 1" in subprocess.check_output(["mtype","-i",vol,"::boot/limine.conf"])


def check(name):
    if name.endswith(("-devices", "-ntfs")):
        with tempfile.TemporaryDirectory() as tmp:
            stick = Path(tmp)/"stick.raw"
            if name.endswith("-ntfs"):
                with stick.open("xb") as f:
                    f.truncate(64 * 1024 * 1024)
                subprocess.run(["mkntfs", "-Q", "-F", "-s", "512", str(stick)], check=True,
                               stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            else:
                subprocess.run(["mkfs.fat", "-C", "-F16", str(stick), "32768"], check=True)
            return boot(name, stick=stick)
    if name not in INSTALL:
        return boot(name)
    with tempfile.TemporaryDirectory() as tmp:
        disk = Path(tmp)/"test.raw"
        with disk.open("xb") as f:
            f.truncate((272 if name.endswith(("-wide","-erase4k")) else 100) * 1024 * 1024)
        shared = name.endswith("-shared")
        offset = 1024 * 1024
        erase = name.endswith(("-erase", "-custom", "-erase4k"))
        if shared or (erase and not name.endswith("-erase4k")):
            subprocess.run(["sgdisk", "-o", "-n", "1:2048:+8M", "-t", "1:0700", str(disk)],
                           stdout=subprocess.DEVNULL, check=True)
            with disk.open("r+b") as f:
                f.seek(offset)
                f.write(b"preserve me")
            if shared:
                offset *= 9
        mbr = name.endswith("-mbr")
        if mbr:
            before = mbr_fixture(disk, "64" in name)
            offset *= 97
        boot(name, disk, "install")
        if erase:
            sector = 4096 if name.endswith("-erase4k") else 512
            with disk.open("rb") as f:
                f.seek(2*sector+32)
                start = int.from_bytes(f.read(8), "little")
                end = int.from_bytes(f.read(8), "little")
                assert start*sector == offset
                limit = 65*offset if name.endswith("-custom") else disk.stat().st_size-16384-sector
                assert (end+1)*sector == limit, (start, end, limit)
        if mbr:
            check_mbr(disk, before, "64" in name)
        for stage, text in (("save", b"native"), ("reopen", b"nativex")):
            boot(name, disk, stage)
            data = subprocess.check_output(["mtype", "-i", f"{disk}@@{offset}", "::workspace/Documents/Untitled.txt"])
            if data != text:
                raise RuntimeError(f"{stage} produced {data!r}")
        if shared:
            with disk.open("rb") as f:
                f.seek(1024 * 1024)
                assert f.read(11) == b"preserve me"
    print(name, "PASS", flush=True)


with concurrent.futures.ThreadPoolExecutor(3) as pool:
    runs = {case: pool.submit(check, case) for case in sys.argv[2:] or CASES + INSTALL}
    failed = False
    for case, run in runs.items():
        if run.exception():
            import traceback
            print(case, "FAIL", flush=True)
            traceback.print_exception(run.exception())
            failed = True
    sys.exit(failed)
