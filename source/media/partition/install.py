"""Local console for the NativeOS media host. No network or VM required."""
import ctypes as c
import fcntl
import os
from contextlib import contextmanager
from pathlib import Path
import struct
import sys
import tempfile
import termios
import tty
import textwrap
import uuid
import zlib

import resize as r
import release
from resize import MIB, Refused, require, tool

CMD = Path("/proc/cmdline").read_text().split()
ORANGE = "native_fw=OPI5PLUS" in CMD
ARM = ORANGE or "native_fw=PI4" in CMD
BIOS = "native_fw=BIOS" in CMD
ROOT = Path("/mnt")
BOOT = ROOT / "boot"
CONFIG = BOOT / "limine/limine.conf"
WORK = ROOT / "workspace"
ESP = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
SYSTEM = Path("/system")
PAYLOAD = SYSTEM / "boot"
EFI_FILE = "BOOTIA32.EFI" if struct.calcsize("P") == 4 else "BOOTX64.EFI"
if not ARM:
    lib = c.CDLL("/install/plan.so")
    for fn in (lib.scan, lib.select_gap, lib.boot_gap, lib.edit, lib.commit_plan):
        fn.restype = c.c_char_p
row = (c.c_uint64 * 3)()


class Refresh(Exception):
    pass


class Cancel(Exception):
    pass


lines = []
title = b"Install and maintenance"


def draw(prompt=None):
    if graphics:
        visible = lines[-18:] + [b">  " + prompt.encode()] if prompt is not None else lines[-19:]
        lib.view_draw(title, (c.c_char_p * len(visible))(*visible), len(visible))


def say(text):
    print("   " + text.replace("\n", "\n   "))
    if graphics:
        for line in text.split("\n"):
            lines.extend(s.encode("ascii", "replace") for s in textwrap.wrap(line, 76) or [""])
        del lines[:-19]
        draw()
    if serial:
        print(text, file=serial, flush=True)


def heading(name):
    global title
    title = name.encode()
    lines.clear()
    print("\033[2J\033[H\n   \033[1;37mNativeOS   \033[1;36m/   "+name+"\033[0m")
    print("   \033[36m"+"-"*70+"\033[0m\n")


def key(prompt=None):
    draw(prompt)
    ch = sys.stdin.read(1).lower()
    if ch in ("", "\x1b", "\x03"):
        raise Cancel
    return ch


def number(prompt, maximum=None, default=None, all_space=False):
    say(prompt)
    print("   > ", end="")
    digits = ""
    while True:
        ch = key(digits)
        if all_space and ch == "a" and not digits:
            return "all"
        if maximum and ch == "r":
            raise Refresh
        if ch in "\r\n":
            print()
            return int(digits) if digits else default or 0
        if ch in "\b\x7f" and digits:
            digits = digits[:-1]
            print("\b \b", end="")
        if ch in "0123456789" and len(digits) < 10:
            digits += ch
            print(ch, end="")
            if maximum and int(digits)*10 > maximum:
                print()
                return int(digits)


def partition_size(sector, capacity, erase=False):
    unit = MIB // sector
    minimum = 128 if ARM else 64 if sector == 512 else 66560//unit
    maximum = min(capacity, 0xffffffff)//unit
    require(minimum <= maximum, "Too little space for NativeOS.")
    fits = capacity <= 0xffffffff
    if erase and fits:
        default, choice = "all", "   [a or Enter] Use all"
    else:
        default = min(maximum, 1024)
        choice = ("   [a] Use all" if fits else "   FAT32 limit") + f"   [Enter] {default} MiB"
    size = number(f"Size in MiB   {minimum} to {maximum}{choice}", default=default, all_space=fits)
    if size == "all":
        return capacity
    require(minimum <= size <= maximum, "Outside usable range.")
    return size*unit


def choose(items, prompt):
    require(items, "No eligible target.")
    say("\n".join(f"  {i}   {title}" for i, (title, _) in enumerate(items, 1)))
    n = number(prompt + " by number   [r] Refresh   [esc] Cancel", len(items))
    require(1 <= n <= len(items), "Invalid choice.")
    return items[n-1][1]


def confirm(word):
    print("\033[1;33m", end="")
    say(f"\nType {word} to confirm. Any other key cancels.")
    print("\033[0m   > ", end="")
    for i, ch in enumerate(word.lower()):
        if key(word[:i]) != ch:
            raise Cancel
        print(ch, end="")
    print()
    draw(word)
    return True


def checked(err):
    if err:
        raise Refused(err.decode())


def layout(info, parts):
    if not parts:
        return {}
    table, raw, stamp = r.table(info, next(iter(parts)), inspect=True)
    require(table == {i: v[:2] for i, v in parts.items()}, "Kernel and partition table differ.")
    return {i: r.entry(raw, stamp, i) for i in table}


def drive_label(info):
    label = f"{info['path']}   {info['size']//MIB} MiB   {info['transport'].upper()}"
    if info.get("mbr"):
        label += "   MBR"
    serial = (info["serial"] or "").strip()
    return label + (f"   Serial {serial!r}" if serial else "")


def controller(info, ns):
    route = Path("/sys/class/block", Path(info["path"]).name).resolve()
    pci = next((p for p in route.parents if p.name.startswith("0000:") and (p/"class").exists()), None)
    require(pci and int((pci/"class").read_text(), 16) == (0x010802 if ns else 0x010601),
            "Requires direct AHCI or NVMe.")
    bus, slot, fn = (int(v, 16) for v in pci.name[5:].replace(".", ":").split(":"))
    key = 0x80000000 | bus << 16 | slot << 11 | fn << 8
    device = int((pci/"device").read_text(), 16) << 16 | int((pci/"vendor").read_text(), 16)
    port = 0
    if not ns:
        ata = next((s for s in route.parts if s.startswith("ata") and s[3:].isdigit()), None)
        require(ata, "Missing SATA port.")
        # libata exposes port_no as one-based. AHCI Px registers start at zero.
        port = int(Path("/sys/class/ata_port", ata, "port_no").read_text()) - 1
        require(0 <= port < 32, "Unsupported SATA port.")
    return struct.pack("<III", key, device, port)


def disks(installing=False):
    for dev in sorted(Path("/sys/block").iterdir()):
        path = "/dev/" + dev.name
        try:
            info, parts = r.hardware(path, pi=ARM)
            if ARM:
                if ORANGE:
                    # Native mounts USB storage through xHCI. Linux also exposes
                    # EHCI/OHCI drives, which would lose the workspace at reboot.
                    route=Path("/sys/dev/block",info["maj:min"]).resolve()
                    if info["transport"]!="usb" or not any((p/"driver").resolve().name in
                        ("xhci-hcd","xhci_hcd","xhci-pci") for p in route.parents):
                        continue
                if info["size"] > 1<<41 or (info["transport"]=="usb" and info["size"]==1<<41):
                    continue  # READ(10) and the native capacity probe use 32-bit LBAs.
                if info["size"] >= 256*MIB and b"CD001" not in r.read(path,32768,8):
                    yield drive_label(info), (info, parts, {}, 0)
                continue
            if (BIOS and info["transport"] == "usb") or (info["mbr"] and not BIOS and not installing):
                continue
            rows = layout(info, parts)
            # Skip hybrid ISO and multiboot USB media, including virtual CD sources.
            if b"CD001" in r.read(path, 32768, 8) or any(
                    v[56:].decode("utf-16le", "ignore").rstrip("\0").upper() == "VTOYEFI"
                    for v in rows.values()):
                continue
            ns = int((dev / "nsid").read_text()) if info["transport"] == "nvme" else 0
            if info["transport"] != "usb":
                controller(info, ns)
            label = drive_label(info)
            if info["transport"] == "usb":
                label += "   RAM workspace"
            yield label, (info, parts, rows, ns)
        except (Refused, OSError, ValueError, KeyError):
            continue


def recheck(target):
    info, parts, rows, _ = target
    current = r.hardware(info["path"])
    require(current == (info, parts) and layout(*current) == rows, "Disk changed. Rescan.")


def scan(f, info):
    checked(lib.scan(f.fileno(), c.c_uint64(info["size"]), info["sector"], int(info["mbr"])))


def refresh(f):
    fcntl.ioctl(f.fileno(), 0x125f)  # BLKRRPART


def spaces(target, f):
    info, parts, rows, _ = target
    scan(f, info)
    unit = MIB // info["sector"]
    if info["mbr"]:
        require(len(parts) < 4, "MBR needs a free primary partition slot.")
    elif BIOS:
        checked(lib.boot_gap(None, None))
    choices = []
    while lib.gap(len(choices), row):
        start, count, shrink = row
        title = f"Shorten FAT32 partition {shrink}" if shrink else f"Free from sector {start}"
        choices.append((f"{title}   {count//unit} MiB", (len(choices), shrink, count//unit)))
    if len(parts) < 128 and info["transport"] != "usb":
        for i, (start, count, node) in parts.items():
            try:
                kind, _ = r.filesystem(node)
            except Refused:
                continue
            if (count//unit >= 64 + (64 if unit == 2048 else 66560//unit)
                    and rows[i][:16] == uuid.UUID(r.TYPES[kind]).bytes_le and not any(rows[i][48:56])):
                choices.append((f"Shrink {kind}   {node}   {count//unit} MiB",
                                (None, i, count//unit-64)))
    return choose(choices, "Choose space")


def partition(target, f):
    info, parts, rows, _ = target
    scan(f, info)
    unit = MIB // info["sector"]
    i = choose([(f"{node}   {n//unit} MiB   {uuid.UUID(bytes_le=rows[i][16:32])}", i)
                for i, (_, n, node) in parts.items()], "Select a partition")
    say("\n[s] Resize FAT32    [d] Delete partition and lose access to files")
    action = key()
    require(action in "sd", "Unknown action.")
    size = number("Size in MiB") if action == "s" else 0
    require(size or action == "d", "Cannot resize to zero.")
    checked(lib.edit(i, c.c_uint64(size * unit)))
    say(f"\n{parts[i][2]}   {parts[i][1]//unit} -> {size} MiB")
    confirm("RESIZE" if size else "DELETE")
    recheck(target)
    checked(lib.commit_plan(0))
    refresh(f)
    say("Partition changes verified")


def mbr_menu(target):
    b = r.read(target[0]["path"], 0, 512)
    for i, (_, _, node) in target[1].items():
        if b[430+16*i] == 128 and b[434+16*i] != 0xef:
            vbr = r.read(node, 0, 512)
            if vbr[510:] == b"\x55\xaa":
                return f"/Existing system (partition {i})\n    protocol: bios\n    partition: {i}\n"
    return ""


def mbr_plan(info, temp):
    # Let Limine prepare its own sector images off disk. Publish only its
    # bootstrap and stage two, leaving the disk ID and every partition flag intact.
    before = r.read(info["path"], 0, 63*512)
    require(not any(before[512:]), "Post-MBR area contains data. Existing loader left intact.")
    image = temp/"mbr.img"
    with image.open("xb") as f:
        f.write(before)
        f.truncate(info["size"])
    tool("limine", "bios-install", image)
    staged = r.read(image, 0, len(before))
    return before, staged


def mbr_publish(f, plan):
    before, staged = plan
    previous = os.pread(f.fileno(), len(before), 0)
    require(previous[:446] == before[:446] and previous[510:] == before[510:],
            "Boot area changed. Stop and inspect.")

    def write(start, data):
        require(os.pwrite(f.fileno(), data, start) == len(data), "Short boot write.")
        os.fsync(f.fileno())
        require(os.pread(f.fileno(), len(data), start) == data, "Boot readback failed.")

    try:
        write(512, staged[512:])
        write(0, staged[:440])
    except Exception:
        write(0, previous[:440])
        write(512, previous[512:])
        raise


def install(target, temp):
    info, parts, rows, ns = target
    path, sector = info["path"], info["sector"]
    unit = MIB // sector
    with r.locked_disk(path) as f:
        recheck(target)
        boot = mbr_plan(info, temp) if info["mbr"] else None
        index, shrink, maximum = spaces(target, f)
        size = partition_size(sector, maximum*unit)//unit
        recheck(target)
        if index is None:
            plan = r.plan(path, shrink, size)
            recheck(target)
    if boot:
        say(f"Replace BIOS boot code on {path} with Limine. Keep the MBR table and disk ID.")
        say("Keep the active partition in the menu." if mbr_menu(target) else
            "No chainloadable active partition found. A previous boot manager will stop running.")
        confirm("BOOT")
    backup = None
    if index is None:
        heading("Review   /   Shrink filesystem")
        say(f"\n{plan['node']}   {plan['fs']}   {plan['partuuid']}\n"
            f"Start sector {plan['start']} stays fixed. End sector {plan['start']+plan['count']-1} -> {plan['start']+plan['new_count']-1}\n"
            f"Shrink {plan['count']//unit} to {plan['new_count']//unit} MiB. Release {size} MiB.\n"
            "Back up first. Recovery data stays in RAM until installation succeeds.\n"
            "Shrinking is permanent even if you cancel the following installation.")
        after = r.apply(plan, temp / "resize", confirm, say)
        backup = temp / "resize.backup"
        target = next((t for _, t in disks() if t[0] == info), None)
        require(target and r.snapshot(path, shrink)[0] == after, "Resized disk changed.")
        first = plan["start"] + plan["new_count"]
        parts, rows = target[1:3]
    guid = uuid.uuid4()
    with r.locked_disk(path, writing=True) as f:
        recheck(target)
        scan(f, info)
        if index is not None:
            require(lib.gap(index, row) and row[2] == shrink and row[1]//unit == maximum, "Space changed.")
        else:
            index = 0
            while lib.gap(index, row) and (row[0] != first or row[2]):
                index += 1
            require(lib.gap(index, row) and row[1] >= size*unit, "Released gap not found.")
        checked(lib.select_gap(index, c.c_uint64(size*unit), guid.bytes_le+uuid.uuid4().bytes_le, row))
        if BIOS and not boot:
            slot = c.c_uint64()
            checked(lib.boot_gap(uuid.uuid4().bytes_le, c.byref(slot)))
        first, count, part = row
        heading("Review   /   Install NativeOS")
        if boot:
            guid = uuid.UUID(bytes_le=r.mbr_identity(boot[0], part, first))
            say("Install Limine in the MBR and save the original sector in /boot/original.mbr.")
        elif BIOS:
            say("Create a BIOS boot partition in the alignment gap and install Limine in the MBR.")
        if backup:
            say("Shrink verified. The new partition fits inside the space you released.")
            if plan["fs"] == "ntfs":
                say("Let Windows finish the scheduled disk check next time it starts.")
        say(f"\n{path}   New NativeOS partition {part}   {size} MiB\n"
            f"{guid}   LBA {first} to {first+count-1}")
        if shrink and not backup:
            say(f"Shorten FAT32 partition {shrink} to end at LBA {first-1}.")
        confirm("RESIZE" if shrink and not backup else "INSTALL")
        recheck(target)
        say("Saving and verifying. Keep power connected.")
        checked(lib.commit_plan(0))
        try:
            fresh = format_volume(f, info, ns, part, first, count, guid, backup, boot)
            if boot:
                recheck(fresh)
                mbr_publish(f, boot)
        except Exception:
            if r.hardware(path)[0] == info:
                checked(lib.commit_plan(1))
                refresh(f)
            raise
        if BIOS and not boot:
            bios_install(fresh, slot.value)
    complete(fresh, part)


def bios_install(target, slot):
    recheck(target)
    tool("limine", "bios-install", target[0]["path"], slot)
    os.sync()


def format_volume(f, info, ns, part, first, count, guid, backup=None, boot=None):
    path, sector = info["path"], info["sector"]
    refresh(f)
    new, current = r.hardware(path)
    entries = layout(new, current)
    require(new == info and part in current and current[part][:2] == (first, count)
            and entries[part][:32] == uuid.UUID(ESP).bytes_le+guid.bytes_le,
            "New partition identity differs.")
    node = current[part][2]
    spc = r.fat_cluster(count, sector)
    # Use one-sector tracks so DOS geometry cannot shorten the FAT.
    tool("mkfs.fat", "-F", "32", "-g", "1/1", "-s", spc,
         "-h", first if first <= 0xffffffff else 0, "-n", "NATIVEOS", node)
    fresh = new, current, entries, ns
    publish(fresh, part, backup, boot)
    return fresh


def erase_install(target):
    info, parts, _, ns = target
    path, sector = info["path"], info["sector"]
    unit = MIB // sector
    first = 65*unit if ARM else unit
    tail = 0 if ARM else 1 + 16384//sector
    capacity = info["size"]//sector - first - tail
    say("Erase all partitions and files on the selected drive.")
    if ARM:
        say("The boot partition uses 64 MiB. Choose the size for your files.")
    count = partition_size(sector, capacity, erase=True)
    heading("Review   /   Erase and install")
    say(drive_label(info))
    free = capacity - count
    say(f"ALL partitions on {path} will be erased.\n"
        f"NativeOS   {count//unit} MiB   LBA {first} to {first+count-1}\n" +
        (f"Unallocated   {free*sector//1024} KiB" if free else "Using all available space."))
    confirm("ERASE")
    if ARM:
        from pi import install as install_pi
        install_pi(info, parts, count, orange=ORANGE)
        say(("Orange Pi 5 Plus" if ORANGE else "Pi")+" installation complete. Remove the Live media before restarting.")
        return
    guid = uuid.uuid4()
    bios = ["-n", f"2:{tail+1}:{first-1}", "-t", "2:ef02"] if BIOS else []
    with r.locked_disk(path, writing=True) as f:
        recheck(target)
        # Only this confirmed path may replace the entire partition table.
        tool("sgdisk", "--clear", "-a", 1, "-n", f"1:{first}:{first+count-1}",
             "-t", "1:ef00", "-u", f"1:{guid}", "-c", "1:NativeOS", *bios, path)
        fresh = format_volume(f, dict(info, mbr=False), ns, 1, first, count, guid)
        if BIOS:
            bios_install(fresh, 2)
    complete(fresh, 1)


@contextmanager
def volume(target, i, write=False):
    recheck(target)
    node = target[1][i][2]
    tool("mount", "-t", "vfat", "-o", "nodev,nosuid,noexec,shortname=winnt," + ("rw" if write else "ro"), node, ROOT)
    try:
        yield
    finally:
        tool("umount", ROOT)


def profile(target, i):
    info, parts, rows, ns = target
    start, count, node = parts[i]
    sector = info["sector"]
    entry = rows[i]
    require(entry[:16] == uuid.UUID(ESP).bytes_le and not any(entry[48:56]), "Expected dedicated ESP.")
    b = r.read(node, 0, sector)
    require(0 < count <= 0xffffffff and count >= (131072 if sector == 512 else 66560)
            and b[71:82] == b"NATIVEOS   " and b[82:90] == b"FAT32   " and b[16] == 2
            and int.from_bytes(b[11:13], "little") == sector
            and int.from_bytes(b[32:36], "little") == count, "Invalid NATIVEOS FAT32.")
    data = struct.pack("<8s16sQQBBH4sI", b"NATIVE01", entry[16:32], start, count, i,
                       2 if info["mbr"] else info["transport"] == "usb", sector if sector != 512 else 0, b[67:71], ns)
    return data + struct.pack("<I", zlib.crc32(data))


def save(path, data):
    with path.open("xb") as out:
        out.write(data)
        out.flush()
        os.fsync(out.fileno())


def binding(target, i):
    info, _, _, ns = target
    data = profile(target, i) + (bytes(12) if info["transport"] == "usb" else controller(info, ns))
    return data + struct.pack("<I", zlib.crc32(data))


def other_system(target):
    if target[0]["mbr"]:
        return mbr_menu(target)
    if BIOS:
        return ""
    matches = []
    for _, other in disks():
        if other[0]["transport"] == "usb":
            continue
        for index, entry in other[2].items():
            if entry[:16] != uuid.UUID(ESP).bytes_le:
                continue
            try:
                with volume(other, index):
                    if (ROOT/"EFI/Microsoft/Boot/bootmgfw.efi").is_file():
                        matches.append(uuid.UUID(bytes_le=entry[16:32]))
            except (Refused, OSError):
                if os.path.ismount(ROOT):
                    raise
    if len(matches) != 1:
        return ""
    return ("/Windows Boot Manager\n    protocol: efi\n"
            f"    path: guid({matches[0]}):/EFI/Microsoft/Boot/bootmgfw.efi\n")


def menu(record, windows, slots, active):
    # A permanently separate base entry survives a failed update or rollback.
    choices = [active] if active == "base" else [active, "base"]
    text = f"# NativeOS {active}\ntimeout: {2 if windows or len(choices)>1 else 0}\ninterface_branding: NativeOS\n"
    for name in choices:
        title = "NativeOS" if name == active else "Original NativeOS (recovery)"
        prefix = "" if name == "base" else name+"/"
        hashes = slots[name][1]
        for arch, suffix in zip(release.ARCHES, hashes):
            text += (f"/{title}\n    if_arch: {arch}\n    protocol: multiboot2\n"
                     f"    path: boot():/boot/{prefix}native-{arch}.elf{suffix}\n")
            for filename, tag in (("native.cat","cat"), ("Alpine.bgrx","wall"), ("quz.ucode","quz"),
                                  ("volume.bin","disk"), ("Console.key","keys")):
                if tag in ("wall","quz") and not (BOOT/filename).exists():
                    continue
                if tag == "keys" and arch != "x86-64":
                    continue
                if tag in ("disk","keys") and record[41] == 1:  # USB installations have a RAM workspace.
                    continue
                text += f"    module_path: boot():/boot/{filename}\n    module_string: {tag}\n"
    return (text+windows).encode()


def publish(target, i, backup=None, boot=None):
    node = target[1][i][2]
    record = binding(target, i)
    files = {ROOT/p.relative_to(SYSTEM): p.read_bytes() for p in SYSTEM.rglob("*") if p.is_file()}
    files[BOOT/"volume.bin"] = record
    files[BOOT/"generation"] = struct.pack("<I", incoming[0])
    files[BOOT/"Console.key"] = bytes(64)  # Unprovisioned. Updates never touch this file.
    files[WORK/"native.cat"] = files[BOOT/"native.cat"]
    if boot:
        files[BOOT/"original.mbr"] = boot[0][:512]
    if backup:
        for entry in backup.iterdir():
            files[WORK/"resize"/entry.name] = entry.read_bytes()
    windows = other_system(target)
    tool("fsck.fat", "-n", node)
    with volume(target, i, True):
        require(not any(ROOT.iterdir()), "Expected empty NATIVEOS partition.")
        for path, data in files.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            save(path, data)
        config = menu(record, windows, {"base": incoming}, "base")
        save(BOOT/"limine.conf", config)
    with volume(target, i):
        require((BOOT/"volume.bin").read_bytes() == record and (BOOT/"limine.conf").read_bytes() == config,
                "Volume binding or menu readback failed.")
    tool("fsck.fat", "-n", node)


def register(target, i):
    start, count, _ = target[1][i]
    guid = target[2][i][16:32]
    heading("UEFI boot menu")
    say(f"{target[1][i][2]}   {uuid.UUID(bytes_le=guid)}\n\nAppend NativeOS last in UEFI boot order.")
    confirm("BOOT")
    recheck(target)
    path = ("\\EFI\\BOOT\\" + EFI_FILE + "\0").encode("utf-16le")
    hd = struct.pack("<BBHIQQ16sBB", 4, 1, 42, i, start, count, guid, 2, 2)
    path = hd + struct.pack("<BBH", 4, 4, len(path)+4) + path + b"\x7f\xff\x04\0"
    option = struct.pack("<IIH", 7, 1, len(path)) + "NativeOS\0".encode("utf-16le") + path

    def var(name):
        return Path("/sys/firmware/efi/efivars") / (name+"-8be4df61-93ca-11d2-aa0d-00e098032b8c")

    order = var("BootOrder")
    before = order.read_bytes() if order.exists() else struct.pack("<I", 7)
    require(before[:4] == struct.pack("<I", 7) and 4 <= len(before) <= 1026 and not len(before)%2,
            "Unexpected BootOrder.")
    used = {n for n, in struct.iter_unpack("<H", before[4:])}
    if var("BootNext").exists():
        used.add(struct.unpack("<IH", var("BootNext").read_bytes())[1])
    for n in range(1024):
        slot = var(f"Boot{n:04X}")
        if slot.exists() and slot.read_bytes() == option:
            break
    else:
        slot = None
        for n in range(1024):
            if n not in used and not var(f"Boot{n:04X}").exists():
                slot = var(f"Boot{n:04X}")
                with slot.open("xb", buffering=0) as out:
                    out.write(option)
                break
        require(slot, "No available UEFI boot number.")
    require(slot.read_bytes() == option, "Boot entry readback failed.")
    if n not in {v for v, in struct.iter_unpack("<H", before[4:])}:
        require((order.read_bytes() if order.exists() else struct.pack("<I", 7)) == before,
                "Boot order changed.")
        before += struct.pack("<H", n)
        order.write_bytes(before)
    require(order.read_bytes() == before, "Boot order unverified.")
    heading("UEFI boot menu")
    say(f"UEFI entry verified   /   NativeOS   /   {target[1][i][2]}")


def complete(target, i):
    heading("Installation complete")
    if BIOS:
        say(f"BIOS installation complete   /   {target[1][i][2]}")
        return
    say(f"Install verified   /   {target[1][i][2]}\n\n[b] Add NativeOS last in UEFI boot order    [esc] Skip")
    if sys.stdin.read(1).lower() == "b":
        register(target, i)


def version(folder, optional=False):
    sig = folder/"Update.sig"
    if optional and not sig.exists():
        return 0, ("", "")
    require(sig.stat().st_size == 336, "Invalid release record.")
    data = sig.read_bytes()
    generation, hashes = release.unpack(folder, data)
    with tempfile.TemporaryDirectory() as tmp:
        msg, signature = Path(tmp)/"msg", Path(tmp)/"sig"
        msg.write_bytes(data[:272])
        signature.write_bytes(data[272:])
        tool("openssl", "pkeyutl", "-verify", "-rawin", "-pubin", "-keyform", "DER",
             "-inkey", "/install/root.der", "-in", msg, "-sigfile", signature)
    return generation, tuple("#"+h for h in hashes)


def state(record):
    require({p.name for p in ROOT.iterdir()} == {"EFI", "boot", "workspace"}
            and {p.name for p in (ROOT/"EFI").iterdir()} == {"BOOT"}
            and {p.name for p in (ROOT/"EFI/BOOT").iterdir()} == {"BOOTIA32.EFI","BOOTX64.EFI"}
            and (BOOT/"volume.bin").read_bytes() == record and WORK.is_dir(), "Foreign installation.")
    slots = {"base": version(BOOT, optional=True)}
    require((BOOT/"generation").read_bytes() == struct.pack("<I", slots["base"][0]),
            "Original release record changed.")
    for bank in ("A","B"):
        try:
            slots[bank] = version(BOOT/bank)
        except (OSError, ValueError, Refused):
            pass  # Unpublished or interrupted slot.
    active = "base"
    if CONFIG.exists():
        with CONFIG.open("rb") as f:
            marker = f.readline(32)
        active = next((n for n in ("base","A","B") if marker == f"# NativeOS {n}\n".encode()), None)
        require(active, "Unknown boot menu.")
    return active, slots


def activate(record, old, update, windows):
    active, slots = old
    if update:
        name = "A" if active != "A" else "B"
        folder = BOOT/name
        folder.mkdir(exist_ok=True)
        # Invalidate the inactive slot before replacing either architecture.
        sig = folder/"Update.sig"
        sig.unlink(missing_ok=True)
        os.sync()
        for arch in release.ARCHES:
            path = folder/f"native-{arch}.elf"
            path.unlink(missing_ok=True)
            save(path, (PAYLOAD/path.name).read_bytes())
        save(sig, (PAYLOAD/sig.name).read_bytes())
        require(version(folder) == incoming, "Update readback failed.")
        slots[name] = incoming
    else:
        ceiling = slots[active][0] if active in slots else 1 << 32
        name = max((k for k in slots if k != active and slots[k][0] < ceiling),
                   key=lambda k: slots[k][0], default="base")
    # Replace only the preferred menu. The original /boot/limine.conf stays intact.
    temp = CONFIG.with_suffix(".new")
    temp.unlink(missing_ok=True)
    save(temp, menu(record, windows, slots, name))
    temp.replace(CONFIG)
    os.sync()
    return name


def existing(action):
    choices = []
    for label, target in disks():
        for i, (_, _, node) in target[1].items():
            try:
                record = binding(target, i)
                with volume(target, i):
                    if action == "I":
                        require(not any(ROOT.iterdir()), "Nonempty.")
                        old = None
                    else:
                        old = state(record)
                        if action == "A" and incoming[0] <= max(v[0] for v in old[1].values()):
                            continue
                        if action == "R" and old[0] == "base":
                            continue
                choices.append((f"{label}   {node}", (target, i, record, old)))
            except (Refused, OSError, ValueError):
                continue
    require(choices, "No eligible target." if action == "I" else "No eligible installed volume.")
    target, i, record, old = choose(choices, "Select an empty partition" if action == "I" else "Select an installation")
    if action == "E":
        return register(target, i)
    heading("Review   /   " + {"I": "Install NativeOS", "A": "Update NativeOS", "R": "Roll back"}[action])
    say(drive_label(target[0]))
    say(f"{target[1][i][2]}   {uuid.UUID(bytes_le=record[8:24])}")
    if action == "I":
        confirm("INSTALL")
        with r.locked_disk(target[0]["path"]):
            publish(target, i)
        return complete(target, i)
    update = action == "A"
    word = "UPDATE" if update else "ROLLBACK"
    current = old[1].get(old[0])
    say("Active generation " + (str(current[0]) if current else "unavailable"))
    say(f"Install generation {incoming[0]}" if update else "Restore the previous available release.")
    confirm(word)
    windows = other_system(target)
    with r.locked_disk(target[0]["path"]):
        require(binding(target, i) == record, "Partition changed.")
        with volume(target, i, True):
            require(state(record) == old, "Installation changed.")
            selected = activate(record, old, update, windows)
        with volume(target, i):
            active, slots = state(record)
            require(active == selected and selected in slots, "Boot selection readback failed.")
    say(word.capitalize()+" verified")


def run(action):
    if action in "IAER":
        return existing(action)
    target = choose(list(disks(installing=action == "D")), "Attached drives")
    info = target[0]
    heading("Partitions" if action == "P" else "Install   /   Storage")
    identity = f"   WWN {info['wwn']!r}" if info["wwn"] else ""
    parts = (f"{node}   {count*info['sector']//MIB} MiB   LBA {start} to {start+count-1}"
             for start, count, node in target[1].values())
    say(f"{drive_label(info)}\n{info['sector']} bytes per sector{identity}\n\n" + "\n".join(parts))
    if action == "P":
        with r.locked_disk(target[0]["path"], writing=True) as f:
            recheck(target)
            partition(target, f)
        return
    shared = not ARM and (BIOS or not info["mbr"])
    say("\nStorage options   /   [esc] Cancel")
    if shared:
        say("[k] Keep existing partitions and choose space")
    else:
        say("This boot layout requires a dedicated drive.")
    say("[f] Erase drive and install")
    choice = key()
    if choice == "f":
        erase_install(target)
    elif choice == "k" and shared:
        install(target, Path(tempfile.mkdtemp(dir="/run")))
    else:
        raise Cancel


def main():
    global incoming
    if not ARM:
        require(BIOS or "native_fw=UEFI" in CMD, "Unknown firmware.")
        require(graphics or Path("/sys/class/graphics/fb0").exists(), "No visible installer display.")
        if "lm" not in Path("/proc/cpuinfo").read_text().split():
            tables = Path("/sys/firmware/acpi/tables")
            require((tables/"APIC").exists() and not any((tables/t).exists() for t in ("DMAR", "IVRS")),
                    "i686 disk access requires a local APIC and direct DMA. Use Live on this machine.")
        incoming = version(PAYLOAD, optional=True)
    heading("Install and maintenance")
    say("Install and maintenance   /   " + ("Orange Pi 5 Plus" if ORANGE else "Pi 4" if ARM else "BIOS" if BIOS else "UEFI"))
    if ORANGE:
        say("Use a separate USB drive on the USB 3 host. Keep the existing U-Boot firmware.")
    say("[d] Install to drive")
    if not ARM:
        say("[p] Manage partitions")
        if not BIOS:
            say("[i] Install to prepared partition     [e] Register UEFI entry")
        say("[a] Update NativeOS      [r] Roll back")
    say("[esc] Cancel   /   Back up your files before making changes.")
    try:
        action = key().upper()
    except Cancel:
        return
    require(action in ("D" if ARM else "DPAR" if BIOS else "DPIEAR"), "Unknown selection.")
    require(action != "A" or incoming[0], "No valid signed system release.")
    while True:
        try:
            run(action)
            if action != "E":
                return
            say("[enter] Check another boot entry   [esc] Finish")
            if sys.stdin.read(1) not in "\r\n":
                return
        except Refresh:
            heading("Rescan drives")
        except Cancel:
            say("\nCancelled. Completed operations remain in effect.")
            return


if __name__ == "__main__":
    port = "ttyS2" if ORANGE else "ttyAMA0" if ARM else "ttyS0"
    serial = open("/dev/"+port, "w") if port in Path("/proc/consoles").read_text() and os.ttyname(0)!="/dev/"+port else None
    original = termios.tcgetattr(0)
    try:
        tty.setcbreak(0)
        graphics = not ARM and lib.view_open()
        if serial and graphics:
            print("NativeOS installer framebuffer", file=serial, flush=True)
        current = termios.tcgetattr(0)
        current[3] &= ~termios.ISIG  # Ctrl+C cancels prompts only, never an active write.
        termios.tcsetattr(0, termios.TCSANOW, current)
        try:
            main()
        except (Refused, OSError, ValueError, KeyError, IndexError) as e:
            say(f"\nStopped. {e}\nInspect the disk if writes began.")
        say("\nRemove the installation media. Press r to restart.")
        for ch in iter(lambda: sys.stdin.read(1), ""):
            if ch.lower() == "r":
                break
    finally:
        if not ARM:
            lib.view_close()
        termios.tcsetattr(0, termios.TCSANOW, original)
