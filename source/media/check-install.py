#!/usr/bin/env python3
"""Exercise the production installer with disposable Q35 disks and OVMF variables."""
import filecmp
import pathlib
import shutil
import struct
import tempfile
import time
import uuid
import zlib

from check import Guest, MiB, run
from partition.resize import gpt

ESP = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le
GLOBAL = uuid.UUID("8be4df61-93ca-11d2-aa0d-00e098032b8c").bytes_le
CANARY = b"unrelated data\n" * 60000
FILES = {"hello.txt": b"Preserve my files.\n", "filled.dat": bytes(range(256))*12289}


def variable(raw, key):
    """Read one live EFI global from either OVMF variable-header layout."""
    name = (key+"\0").encode("utf-16le")
    start = 0
    while True:
        at = raw.find(GLOBAL+name, start)
        if at < 0:
            raise AssertionError("missing OVMF variable "+key)
        start = at+1
        n, size = struct.unpack_from("<II", raw, at-8)
        if n == len(name) and any(raw[at-i:at-i+3] == b"\xaa\x55\x3f" for i in (16, 44)):
            data = at+16+n
            assert size <= len(raw)-data
            return raw[data:data+size]


def registration(vars_path, before, guid, part, first, count):
    raw = vars_path.read_bytes()
    order = variable(raw, "BootOrder")
    assert order[:-2] == before and order[-2:] not in [before[i:i+2] for i in range(0, len(before), 2)]
    option = variable(raw, "Boot%04X" % int.from_bytes(order[-2:], "little"))
    flags, length = struct.unpack_from("<IH", option)
    name = "NativeOS\0".encode("utf-16le")
    assert flags == 1 and option[6:6+len(name)] == name
    path = option[6+len(name):]
    assert len(path) == length
    assert path[:42] == struct.pack("<BBHIQQ16sBB", 4, 1, 42, part, first, count, guid, 2, 2)
    file = "\\EFI\\BOOT\\BOOTX64.EFI\0".encode("utf-16le")
    assert path[42:] == struct.pack("<BBH", 4, 4, 4+len(file)) + file + b"\x7f\xff\x04\x00"


def create(root, mode):
    disk = root/"test.img"
    with disk.open("xb") as dst:
        dst.truncate((162 if mode == "resize" else 96)*MiB)
        if mode == "hidden":
            dst.seek(10*MiB)
            dst.write(b"still in use")
    if mode in ("sata", "hidden"):
        return disk
    size = 160 if mode == "resize" else 8
    run("sgdisk", "-o", "-n", f"1:2048:+{size}M", "-t", "1:0700", str(disk))
    with disk.open("r+b") as dst:
        dst.seek(MiB)
        if mode != "resize":
            dst.write(CANARY)
            dst.seek(9*MiB-len(CANARY))
            dst.write(CANARY)
        else:
            donor = root/"donor.img"
            with donor.open("xb") as f:
                f.truncate(size*MiB)
            run("mkfs.fat", "-F32", "-n", "SHARED", "-h", "2048", str(donor))
            for name, data in FILES.items():
                (root/name).write_bytes(data)
                run("mcopy", "-i", str(donor), str(root/name), "::"+name)
            with donor.open("rb") as src:
                shutil.copyfileobj(src, dst)
    return disk


def part_info(disk, number):
    with disk.open("rb") as f:
        f.seek(1024+(number-1)*128)
        entry = f.read(128)
    kind, guid, first, last = struct.unpack_from("<16s16sQQ", entry)
    return kind, guid, first, last-first+1


def check_fat(root, disk, first, count):
    out = root/"readback.img"
    with disk.open("rb") as src, out.open("wb") as dst:
        src.seek(first*512)
        for _ in range(count//2048):
            dst.write(src.read(MiB))
    assert out.stat().st_size == count*512
    run("fsck.fat", "-n", str(out))
    return str(out)


def choose(guest, refresh=False, size=64):
    guest.maintenance()
    guest.key("d")
    guest.expect("Attached drives",90)
    guest.key("1")
    guest.expect("Storage options")
    guest.key("k")
    guest.expect("Choose space")
    if refresh:
        guest.key("r")
        expect_again(guest, "Attached drives", 2)
        guest.key("1")
        expect_again(guest, "Storage options", 2)
        guest.key("k")
        expect_again(guest, "Choose space", 2)
    guest.key("1")
    guest.expect("Size in MiB")
    guest.key(*str(size), "ret")


def expect_again(guest, text, count):
    end = time.monotonic()+15
    while time.monotonic() < end:
        if guest.serial.read_text(errors="replace").count(text) >= count:
            return
        time.sleep(.1)
    raise AssertionError("missing repeated prompt "+text)


def exercise(root, mode):
    disk = create(root, mode)
    sata = mode == "sata"
    readonly = mode in ("hidden", "cancel")
    if readonly:
        shutil.copyfile(disk, root/"before.img")
    previous = part_info(disk, 1)
    vars_path = root/(mode+".fd")
    with Guest(root, disk, mode, sata=sata) as guest:
        choose(guest, mode == "cancel")
        if mode == "hidden":
            guest.expect("Disk is unreadable or contains data", timeout=45)
        else:
            word = "resize" if mode == "resize" else "install"
            guest.expect("Type "+word.upper(), timeout=45)
            guest.screen(mode+"-review")
            if mode == "cancel":
                guest.key("esc")
                guest.expect("Cancelled.")
            else:
                guest.key(*word)
                guest.expect("Install verified", timeout=60)
                guest.key("b")
                guest.expect("Type BOOT")
                before = variable(vars_path.read_bytes(), "BootOrder")
                guest.key(*"boot")
                guest.expect("UEFI entry verified")
                guest.screen(mode+"-complete")
        guest.quit()
    if readonly:
        assert filecmp.cmp(root/"before.img", disk, shallow=False)
        print("PASS", mode, "unchanged disk", flush=True)
        return
    part = 1 if sata else 2
    kind, guid, first, count = part_info(disk, part)
    assert kind == ESP and any(guid) and count == 64*2048
    assert first == {"sata": 1, "nvme": 9, "resize": 97}[mode]*2048
    registration(vars_path, before, guid, part, first, count)
    vol = f"{disk}@@{first*512}"
    binding = run("mtype", "-i", vol, "::boot/volume.bin")
    with disk.open("rb") as f:
        f.seek(first*512+67)
        serial = f.read(4)
    expected = struct.pack("<8s16sQQI4sI", b"NATIVE01", guid, first, count, part, serial, 0 if sata else 1)
    assert len(binding) == 72 and binding[:56] == expected+struct.pack("<I", zlib.crc32(expected))
    shutil.copyfile(vars_path, root/"installed.fd")
    with Guest(root, disk, "installed", sata=sata, reuse_vars=True) as guest:
        guest.desktop()
        guest.shutdown()
    assert b"DESKTOP" in run("mdir", "-i", vol, "::workspace").upper()
    check_fat(root, disk, first, count)
    assert b"No problems found" in run("sgdisk", "-v", str(disk))
    if mode == "resize":
        assert part_info(disk, 1) == (*previous[:3], 96*2048)
        donor = check_fat(root, disk, 2048, 96*2048)
        for name, data in FILES.items():
            assert run("mtype", "-i", donor, "::"+name) == data
    if mode == "nvme":
        assert part_info(disk, 1) == previous
        with disk.open("rb") as f:
            for offset in (MiB, 9*MiB-len(CANARY)):
                f.seek(offset)
                assert f.read(len(CANARY)) == CANARY
    print("PASS", mode, "install, UEFI boot order, installed writes, shutdown, GPT and FAT", flush=True)


def wide_sector(root, sector):
    # Use a regular file with a logical block size supplied by the virtual NVMe.
    size = 66560 * sector // MiB
    disk = root/"wide.img"
    with disk.open("xb") as f:
        f.truncate((size+2)*MiB)
    var = root/"wide.fd"
    with Guest(root, disk, "wide", sector=sector) as g:
        choose(g, size=size)
        g.expect("Type INSTALL", timeout=90)
        g.key(*"install")
        g.expect("Install verified", timeout=90)
        g.key("b")
        g.expect("Type BOOT")
        before = variable(var.read_bytes(), "BootOrder")
        g.key(*"boot")
        g.expect("UEFI entry verified")
        g.quit()
    with disk.open("rb") as f:
        f.seek(2*sector)
        kind, guid, first, last = struct.unpack("<16s16sQQ", f.read(48))
        assert kind == ESP and first == MiB//sector and last-first+1 == 66560
        f.seek(MiB+11)
        assert int.from_bytes(f.read(2), "little") == sector
    registration(var, before, guid, 1, first, last-first+1)
    assert gpt(disk, disk.stat().st_size, 1, sector)[0] == {1: (first, last-first+1)}
    shutil.copyfile(var, root/"installed.fd")
    with Guest(root, disk, "installed", reuse_vars=True, sector=sector) as g:
        g.desktop()
        g.shutdown()
    assert b"DESKTOP" in run("mdir", "-i", f"{disk}@@{MiB}", "::workspace").upper()
    print("PASS", sector, "byte sectors, install, registered boot and workspace writes", flush=True)


def maintenance(root):
    disk = create(root, "resize")
    saved = root/"before.img"
    shutil.copyfile(disk, saved)
    for mode, keys in (("cancel-delete", "d"), ("shrink", "s"), ("grow", "s"), ("delete", "d")):
        with Guest(root, disk, mode) as g:
            g.maintenance()
            if mode=="cancel-delete":
                time.sleep(.5)
                g.screen("maintenance")
            g.key("p")
            g.expect("Attached drives",90)
            g.key("1")
            g.expect("Select a partition")
            if mode=="cancel-delete":
                time.sleep(.3)
                g.screen("partitions")
            g.key("1",keys)
            if keys == "s":
                g.expect("Size in MiB")
                size=96 if mode=="shrink" else 144
                g.key(*str(size),"ret")
            word = "resize" if keys == "s" else "delete"
            g.expect("Type "+word.upper())
            if mode == "cancel-delete":
                g.key("esc")
                g.expect("Cancelled.")
            else:
                g.key(*word)
                g.expect("Partition changes verified", 45)
            g.quit()
        if mode == "cancel-delete":
            assert filecmp.cmp(saved,disk,shallow=False)
        elif keys == "s":
            assert part_info(disk,1)[2:] == (2048,size*2048)
            donor = check_fat(root,disk,2048,size*2048)
            for name,data in FILES.items():
                assert run("mtype","-i",donor,"::"+name)==data
        else:
            with disk.open("rb") as f:
                f.seek(1024)
                assert f.read(128)==bytes(128)
        assert b"No problems found" in run("sgdisk","-v",str(disk))
        print("PASS partition",mode,flush=True)


def firmware_disk(root):
    disk = create(root,"sata")
    with Guest(root,disk,"portable",usb_target=True) as g:
        choose(g)
        g.expect("Type INSTALL",45)
        g.expect("RAM workspace")
        g.key(*"install")
        g.expect("Install verified",60)
        g.key("esc")
        g.quit()
    with Guest(root,disk,"repair",usb_target=True) as g:
        g.maintenance()
        g.key("e")
        g.expect("Select an installation",90)
        for attempt in range(2):
            g.key("1")
            g.expect("Type BOOT")
            g.key(*"boot")
            expect_again(g,"UEFI entry verified",attempt+1)
            if attempt==0:
                order=variable((root/"repair.fd").read_bytes(),"BootOrder")
                g.key("ret")
                expect_again(g,"Select an installation",2)
        assert variable((root/"repair.fd").read_bytes(),"BootOrder")==order
        g.quit()
    with Guest(root,disk,"installed",usb_target=True) as g:
        g.desktop()
        g.shutdown()
    print("PASS USB target, UEFI registration twice without duplicates, boot and shutdown",flush=True)


def alongside(root, kind):
    disk, fs = root/"shared.img", root/"volume.img"
    for path, size in ((disk, 200), (fs, 160)):
        with path.open("xb") as f:
            f.truncate(size * MiB)
    run("sgdisk", "-o", "-n", "1:2048:+160M", "-t", "1:"+("0700" if kind=="ntfs" else "8300"),
        "-n", "2:0:+8M", "-t", "2:0700", disk)
    proof = root/"proof"
    proof.write_bytes(CANARY)
    if kind == "ntfs":
        run("mkntfs", "-FQ", "-s", "512", fs)
        run("ntfscp", fs, proof, "/proof")
    else:
        run("mkfs.ext4", "-q", "-F", fs)
        run("debugfs", "-w", "-R", f"write {proof} proof", fs)
    with disk.open("r+b") as dst, fs.open("rb") as src:
        dst.seek(MiB)
        shutil.copyfileobj(src, dst)
        dst.write(CANARY)
    before = part_info(disk, 1)
    with Guest(root, disk, kind) as g:
        choose(g)
        g.expect("Type SHRINK", 60)
        g.screen(kind+"-review")
        g.key(*"shrink")
        g.expect("Type INSTALL", 90)
        g.key(*"install")
        g.expect("Install verified", 60)
        g.quit()
    assert part_info(disk, 1) == (*before[:3], 96*2048)
    assert part_info(disk, 3)[2:] == (97*2048, 64*2048)
    assert b"No problems found" in run("sgdisk", "-v", disk)
    with disk.open("rb") as src, fs.open("wb") as dst:
        src.seek(MiB)
        for _ in range(96):
            dst.write(src.read(MiB))
        src.seek(161 * MiB)
        assert src.read(len(CANARY)) == CANARY
    data = run("ntfscat", "-f", fs, "/proof") if kind=="ntfs" else run("debugfs", "-R", "cat proof", fs)
    assert data == CANARY
    vol = check_fat(root, disk, 97*2048, 64*2048)
    assert run("mtype", "-i", vol, "::workspace/resize/gpt.bin")
    with Guest(root, disk, "installed") as g:
        g.desktop()
        g.shutdown()
    print("PASS", kind, "same-session shrink, install, data, neighbor and bare-metal boot", flush=True)


if __name__ == "__main__":
    for kind in ("ntfs", "ext4"):
        with tempfile.TemporaryDirectory() as temp:
            alongside(pathlib.Path(temp), kind)
    for test in (maintenance,firmware_disk):
        with tempfile.TemporaryDirectory() as temp:
            test(pathlib.Path(temp))
    for sector in (1024,2048,4096):
        with tempfile.TemporaryDirectory() as temp:
            wide_sector(pathlib.Path(temp), sector)
    for scenario in ("cancel", "hidden", "nvme", "sata", "resize"):
        with tempfile.TemporaryDirectory() as temp:
            exercise(pathlib.Path(temp), scenario)
