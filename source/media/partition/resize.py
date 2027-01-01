#!/usr/bin/env python3
"""Offline disk identity, GPT and MBR checks and filesystem shrink operations for the media host."""

from contextlib import contextmanager
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import uuid
import zlib

SECTORS = (512, 1024, 2048, 4096)
MIB = 1024 * 1024
TYPES = {"ext4": "0fc63daf-8483-4772-8e79-3d69d8477de4",
         "ntfs": "ebd0a0a2-b9e5-4433-87c0-68b6b72699c7"}
COLUMNS = "NAME,PATH,TYPE,MAJ:MIN,SIZE,RO,RM,LOG-SEC,TRAN,SERIAL,WWN,MOUNTPOINTS,PTTYPE"


def fat_cluster(count, sector):
    spc = 1
    while spc < 32768 // sector and count // spc >= 196608:
        spc *= 2
    return spc


class Refused(Exception):
    pass


def require(ok, why):
    if not ok:
        raise Refused(why)


def tool(*args, stdin=""):
    cmd = list(map(str, args))
    r = subprocess.run(cmd, input=stdin, capture_output=True, encoding="utf-8",
                       errors="replace", env={**os.environ, "LC_ALL": "C"})
    if r.returncode:
        raise Refused(f"{cmd[0]} exited {r.returncode}. {(r.stdout + r.stderr)[-800:]!r}")
    return r.stdout


def read(path, start, count):
    with open(path, "rb", buffering=0) as f:
        f.seek(start)
        b = f.read(count)
    require(len(b) == count, f"Short read on {path}")
    return b


def flush(path):
    with open(path, "rb", buffering=0) as f:
        os.fsync(f.fileno())


def save(path, body):
    # Never overwrite an older plan, receipt or recovery file.
    with path.open("x", encoding="ascii") as f:
        json.dump(body, f, indent=2)
        f.write("\n")
        f.flush()
        os.fsync(f.fileno())
    fd = os.open(path.parent, os.O_DIRECTORY | os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def pci_controller(info):
    """Resolve the PCI function behind both direct and multipath namespaces."""
    name = Path(info["path"]).name
    nvme = info["transport"] == "nvme"
    path = Path("/sys/class/block", name).resolve()
    pci = next((p for p in path.parents if p.name.startswith("0000:") and (p/"class").exists()), None)
    if nvme and pci is None:
        pci = Path("/sys/class/nvme", name.rsplit("n", 1)[0], "device").resolve()
    require(pci and pci.name.startswith("0000:") and
            int((pci/"class").read_text(),16)==(0x010802 if nvme else 0x010601),
            "Requires direct AHCI or NVMe.")
    return pci


def arm_target(info, board):
    """Check the actual route. Linux may have bound a driver Native cannot use."""
    bus = info["transport"]
    if info["sector"] != 512 or not 256*MIB <= info["size"] <= 1<<41:
        return False
    if bus == "sd" and board=="PI4":
        return True
    if bus in ("emmc","sd"):
        if board!="OPI5PLUS" or info["size"]<=2*(1<<30):
            return False
        # The two card controllers have different DMA engines. Only the
        # selected host can supply a workspace. Exclude add-in readers.
        path = Path("/sys/dev/block", info["maj:min"]).resolve()
        if bus=="sd":
            # High capacity cards use sector addresses. CSD v1 uses bytes.
            csd=(path/"device/csd").read_text().strip()
            if not re.fullmatch(r"[4-7][0-9a-fA-F]{31}",csd):
                return False
            host, driver, slot = "fe2c0000.mmc", "dwmmc_rockchip", "0000:00:04.0"
        else:
            host, driver, slot = "fe2e0000.mmc", "sdhci-dwcmshc", "0000:00:03.0"
        return any((p.name==host and (p/"driver").resolve().name==driver)
                   or (p.name==slot and (p/"driver").resolve().name=="sdhci-pci"
                       and any((a/"driver").resolve().name=="pci-host-generic" for a in p.parents))
                   for p in path.parents)
    if bus == "usb":
        path = Path("/sys/dev/block", info["maj:min"]).resolve()
        return info["size"] < 1<<41 and any((p/"driver").resolve().name in
            ("xhci-hcd", "xhci_hcd", "xhci-pci") for p in path.parents)
    if board!="OPI5PLUS" or bus != "nvme":
        return False
    name = Path(info["path"]).name
    if Path("/sys/block", name, "nsid").read_text().strip() != "1":
        return False
    pci = pci_controller(info)
    with (pci/"config").open("rb") as config:
        header=config.read(64)
    if len(header)!=64 or header[61]!=1:
        return False
    # QEMU virt has a direct ECAM endpoint. The board has one x4 M.2 root.
    # Leave downstream switches and add-in slots unclaimed. The boot
    # driver can access only the endpoint immediately below this root.
    if pci.name=="0000:01:00.0" and pci.parent.name=="0000:00:00.0":
        return any(p.name=="fe150000.pcie" for p in pci.parents)
    return pci.name=="0000:00:02.0" and any(
        (p/"driver").resolve().name=="pci-host-generic" for p in pci.parents)


def disk_path(disk, *, sd=False):
    require(isinstance(disk, str) and (re.fullmatch(r"/dev/(sd[a-z]+|nvme[0-9]+n[0-9]+)", disk) or
            (sd and re.fullmatch(r"/dev/mmcblk[0-9]+",disk))),
            "Choose a whole internal SATA or NVMe disk by its current /dev name.")
    require(stat.S_ISBLK(os.lstat(disk).st_mode), "Expected a block device.")
    return disk


@contextmanager
def locked_disk(disk, writing=False):
    # Closing the writable descriptor releases the lock and notifies udev.
    disk_path(disk)
    with open(disk, "r+b" if writing else "rb", buffering=0) as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield lock


def hardware(disk, number=None, *, board=None):
    """Reject any use of the entire disk, including other mounted partitions."""
    disk_path(disk, sd=board in ("PI4","OPI5PLUS"))
    tree = json.loads(tool("lsblk", "-JbT", "-o", COLUMNS, disk))["blockdevices"]
    require(len(tree) == 1, "Cannot uniquely identify this disk.")
    dev = tree[0]
    sector = int(dev["log-sec"])
    if not dev.get("tran"):
        route = str((Path("/sys/dev/block") / dev["maj:min"]).resolve())
        dev["tran"] = next((t for t in ("usb", "nvme", "ata") if "/"+t in route), None)
    if board and disk.startswith("/dev/mmcblk"):
        kind=Path("/sys/block",Path(disk).name,"device/type").read_text().strip()
        require(kind in ("SD","MMC"),"Unsupported card.")
        dev["tran"]="sd" if kind=="SD" else "emmc"
    internal = not dev["rm"] and dev["tran"] in ("ata", "sata", "nvme")
    usb = number is None and dev["tran"] == "usb"
    supported = (internal or usb or (board and dev["tran"] in ("sd","emmc"))) and sector in SECTORS
    require(dev["type"] == "disk" and dev["path"] == disk and supported,
            "Requires a fixed SATA or NVMe disk with a supported logical sector size.")
    swaps = {os.path.realpath(x.split()[0]) for x in Path("/proc/swaps").read_text().splitlines()[1:]}
    parts = {}
    for node in [dev, *dev.get("children", [])]:
        path = node["path"]
        sysdev = Path("/sys/dev/block") / node["maj:min"]
        devno = os.lstat(path)
        require(stat.S_ISBLK(devno.st_mode) and
                node["maj:min"] == f"{os.major(devno.st_rdev)}:{os.minor(devno.st_rdev)}",
                "Block device changed during discovery.")
        require(not node["ro"] and not any(node["mountpoints"]) and path not in swaps
                and not any((sysdev / "holders").iterdir()),
                f"{path} is mounted, in use, read-only or active swap. Stop.")
        if node is dev:
            sequence = (sysdev / "diskseq").read_text().strip()
            continue
        require(node["type"] == "part" and not node.get("children"),
                "This disk contains a stacked block device.")
        index = int((sysdev / "partition").read_text())
        require(index not in parts, "Duplicate kernel partition numbers.")
        # Linux sysfs reports start in units of 512 bytes even on 4Kn media.
        start = int((sysdev / "start").read_text()) * 512
        require(start % sector == 0 and node["size"] % sector == 0, "Unaligned kernel partition.")
        parts[index] = (start // sector, node["size"] // sector, path)
    require(number is None or number in parts, "Partition number is missing.")
    identity = {k: dev[k] for k in ("path", "size", "serial", "wwn", "maj:min")}
    identity.update(mbr=dev.get("pttype") == "dos", transport=dev["tran"], sector=sector, diskseq=sequence, boot=Path("/proc/sys/kernel/random/boot_id").read_text().strip())
    if board:
        require(arm_target(identity,board),"No bootable controller for this ARM board.")
    return identity, parts


def gpt(disk, nbytes, number, sector, *, inspect=False):
    """Read and cross-check both standard GPTs independently of the editor."""
    require(sector in SECTORS, "Unsupported logical sector size.")
    tail = 1 + 16384 // sector
    sectors = nbytes // sector
    require(nbytes % sector == 0 and sectors > 2 * tail + 1 and 1 <= number <= 128, "Invalid disk geometry.")
    pmbr = read(disk, 0, sector)
    require(pmbr[510:512] == b"\x55\xaa" and pmbr[446] == 0 and pmbr[450] == 0xee
            and struct.unpack_from("<II", pmbr, 454) == (1, min(0xffffffff, sectors - 1))
            and not any(pmbr[462:510]), "Missing or hybrid protective MBR.")
    copies = []
    for h, other, pos in [(1, sectors - 1, 2), (sectors - 1, 1, sectors - tail)]:
        header = read(disk, h * sector, sector)
        sig, ver, size, crc, reserved, here, there, lo, hi, guid, entries, count, width, check = \
            struct.unpack_from("<8sIIIIQQQQ16sQIII", header)
        require((sig, ver, size, reserved, here, there, entries, count, width)
                == (b"EFI PART", 65536, 92, 0, h, other, pos, 128, 128)
                and tail + 1 <= lo <= hi < sectors - tail and any(guid)
                and zlib.crc32(header[:16] + bytes(4) + header[20:92]) == crc,
                "Unsupported or damaged GPT header.")
        raw = read(disk, pos * sector, 16384)
        require(zlib.crc32(raw) == check, "Damaged GPT partition array.")
        copies.append((lo, hi, guid, raw))
    require(copies[0] == copies[1], "The two GPT copies disagree.")
    parts, ids = {}, set()
    for i in range(128):
        row = raw[i * 128:(i + 1) * 128]
        if not any(row[:16]):
            require(not any(row), "Non-empty unused GPT entry.")
            continue
        start, end, flags = struct.unpack_from("<QQQ", row, 32)
        require(lo <= start <= end <= hi and any(row[16:32]) and row[16:32] not in ids,
                "Invalid or duplicated partition identity.")
        require(all(end < a or start >= a + n for a, n in parts.values()), "Overlapping partitions.")
        ids.add(row[16:32])
        parts[i + 1] = (start, end - start + 1)
    require(number in parts, "Missing GPT partition.")
    i = (number - 1) * 128
    require(inspect or not any(raw[i + 48:i + 56]), "Partition has protected or special GPT attributes.")
    # util-linux may standardise the obsolete end CHS of the protective entry.
    fingerprint = pmbr[:451] + pmbr[454:] + guid + struct.pack("<QQ", lo, hi)
    return parts, raw, fingerprint


def table(info, number, inspect=False):
    disk, size, sector = info["path"], info["size"], info["sector"]
    if not info.get("mbr"):
        return gpt(disk, size, number, sector, inspect=inspect)
    require(sector == 512 and size // sector <= 0xffffffff, "BIOS MBR requires 512-byte sectors and 32-bit LBAs.")
    b = read(disk, 0, sector)
    require(b[510:] == b"\x55\xaa" and all(read(disk, a, 8) != b"EFI PART"
            for a in (sector, size-sector)), "Missing MBR or conflicting GPT.")
    parts = {}
    active = 0
    for i in range(1, 5):
        e = b[430+i*16:446+i*16]
        if not any(e):
            continue
        start, count = struct.unpack_from("<II", e, 8)
        require(e[0] in (0,128) and e[4] not in (0,5,15,0x85,0xee,0x42,0xfd)
                and start >= 63 and count and start+count <= size//sector
                and all(start+count <= a or start >= a+n for a,n in parts.values()),
                "Unsupported or overlapping primary MBR partitions.")
        active += e[0] == 128
        parts[i] = (start, count)
    require(active <= 1 and number in parts, "Ambiguous MBR layout.")
    return parts, b[446:510], b[:446]


def mbr_identity(sector, i, first):
    return b"MBR1" + sector[440:444] + struct.pack("<II", i, first)


def entry(raw, stamp, i):
    if len(raw) != 64:
        return raw[(i-1)*128:i*128]
    # Same type and identity fields used by the filesystem planner and volume binding.
    e = raw[(i-1)*16:i*16]
    kind = {7:TYPES["ntfs"], 0x83:TYPES["ext4"], 0xef:"c12a7328-f81f-11d2-ba4b-00a0c93ec93b"}.get(e[4])
    ident = mbr_identity(stamp, i, struct.unpack_from("<I", e, 8)[0])
    return (uuid.UUID(kind).bytes_le if kind else bytes(16)) + ident + bytes(96)


def snapshot(disk, number):
    identity, kernel = hardware(disk, number)
    parts, raw, stamp = table(identity, number)
    require({n: (a, b) for n, (a, b, _) in kernel.items()} == parts,
            "Kernel and partition table disagree. Refresh the disk list.")
    node = kernel[number][2]
    start, count = parts[number]
    row = entry(raw, stamp, number)
    identity.update(partition=number, node=node, start=start, count=count,
                    type=str(uuid.UUID(bytes_le=row[:16])),
                    partuuid=str(uuid.UUID(bytes_le=row[16:32])),
                    layout=hashlib.sha256(stamp + raw).hexdigest())
    return identity, stamp, raw


def filesystem(node):
    fields = dict(x.split("=", 1) for x in tool("blkid", "-p", "-o", "export", node).splitlines()
                  if "=" in x)
    require(fields.get("TYPE") in TYPES and fields.get("UUID") and "PTTYPE" not in fields,
            "Only plain ext4 or NTFS volumes are supported. No encryption, RAID or nested tables.")
    return fields["TYPE"], fields["UUID"]


def ext4_size(node):
    info = tool("dumpe2fs", "-h", node)
    fields = {a.strip(): b.strip() for a, b in
              (x.split(":", 1) for x in info.splitlines() if ":" in x)}
    require(fields["Filesystem state"] == "clean" and "Journal device" not in fields
            and "needs_recovery" not in fields["Filesystem features"].split(),
            "ext4 needs recovery or has an external journal.")
    block = int(fields["Block size"])
    return block, int(fields["Block count"]) * block


def ntfs_fit(node, size, sector):
    boot = read(node, 0, sector)
    sectors = struct.unpack_from("<Q", boot, 40)[0]
    require(boot[3:11] == b"NTFS    " and boot[510:512] == b"\x55\xaa"
            and struct.unpack_from("<H", boot, 11)[0] == sector
            and 0 < size - sectors * sector <= boot[13] * sector
            and boot == read(node, size - sector, sector),
            "NTFS size or alternate boot sector does not match the intended partition.")


def editor(disk, number, sectors, *, preview):
    opts = ["--no-act"] if preview else []
    # The caller holds the disk lock from revalidation through readback.
    tool("sfdisk", *opts, "--lock=no", "--wipe", "never", "--wipe-partitions", "never",
         "-N", number, disk, stdin=f"size={sectors}\n")


def plan(disk, number, mib):
    require(type(number) is int and 1 <= number <= 128 and type(mib) is int and mib >= 64,
            "Select a valid partition and at least 64 MiB to release.")
    data, _, _ = snapshot(disk, number)
    node = data["node"]
    kind, fsid = filesystem(node)
    require(data["type"] == TYPES[kind], "Partition type disagrees with the filesystem.")
    sector = data["sector"]
    unit = MIB // sector
    require(mib >= (64 if sector == 512 else 66560 // unit), "Gap too small for a FAT32 installation.")
    count = data["count"] - mib * unit
    require(data["start"] % unit == 0 and count % unit == 0 and count >= 64 * unit,
            "Use MiB-aligned partitions and retain at least 64 MiB.")
    goal = count * sector
    if kind == "ext4":
        block, old = ext4_size(node)
        require(old == data["count"] * sector and goal % block == 0, "ext4 geometry differs.")
        tool("e2fsck", "-fn", node)
        minimum = int(tool("resize2fs", "-P", node).strip().split()[-1])
        require(minimum > 0 and goal >= minimum * block + 16 * MIB,
                "Leave more headroom above the estimated ext4 minimum.")
    else:
        ntfs_fit(node, data["count"] * sector, sector)
        names = tool("ntfsls", "--all", "--system", node).casefold().splitlines()
        require("hiberfil.sys" not in names,
                "Windows hibernation file found. Disable hibernation and fully shut down first.")
        tool("ntfsresize", "--no-action", "--size", goal, node)
    editor(disk, number, count, preview=True)
    return dict(data, fs=kind, fsuuid=fsid, release_mib=mib, new_count=count,
                volume=hashlib.sha256(read(node, 0, MIB)).hexdigest())


def shrink(p):
    node, n, sector = p["node"], p["new_count"], p["sector"]
    if p["fs"] == "ext4":
        tool("e2fsck", "-pf", node)
        tool("resize2fs", node, f"{n * sector // 512}s")
        flush(node)
        tool("e2fsck", "-fn", node)
        require(ext4_size(node)[1] == n * sector, "Unexpected resized ext4 length.")
    else:
        tool("ntfsresize", "--size", n * sector, node, stdin="y\n")
        flush(node)
        ntfs_fit(node, n * sector, sector)
    require(filesystem(node) == (p["fs"], p["fsuuid"]), "Filesystem identity changed.")


def commit(p, backup, report):
    disk, number, mib = p["path"], p["partition"], p["release_mib"]
    require(plan(disk, number, mib) == p, "Disk changed during confirmation. Nothing applied.")
    backup.mkdir(mode=0o700)
    table = backup / ("mbr.bin" if p.get("mbr") else "gpt.bin")
    if p.get("mbr"):
        table.write_bytes(read(disk, 0, 512))
    else:
        tool("sgdisk", "--backup=" + str(table), disk)
    flush(table)
    save(backup / "before.json", p)
    before, stamp, raw = snapshot(disk, number)
    require(all(p[k] == v for k, v in before.items())
            and hashlib.sha256(read(p["node"], 0, MIB)).hexdigest() == p["volume"],
            "Disk changed during backup.")
    sector = p["sector"]
    saved = table.read_bytes()
    if p.get("mbr"):
        expected = read(disk, 0, 512)
    else:
        # GPT tools may store only the first 512 bytes of each header block.
        width = (len(saved) - len(raw)) // 3
        require(width in (512, sector), "Unexpected GPT backup geometry.")
        expected = b"".join(read(disk, pos, width) for pos in (0, sector, p["size"]-sector)) + raw
    require(saved == expected, "The saved partition map differs from the source.")
    report(f"Map saved to {table}. Shrinking {p['node']} first. Do not interrupt.")
    shrink(p)
    require(snapshot(disk, number) == (before, stamp, raw),
            "Disk changed after filesystem resize. Keeping the original partition end.")
    report("Filesystem verified. Committing the partition end.")
    editor(disk, number, p["new_count"], preview=False)
    flush(disk)
    return stamp, raw


def apply(p, file, confirm_action, report=print):
    disk, number, mib = p["path"], p["partition"], p["release_mib"]
    with locked_disk(disk):
        require(plan(disk, number, mib) == p, "Plan is stale. Refresh and save a new one.")
    if not confirm_action("SHRINK"):
        return
    backup = file.with_name(file.name + ".backup")
    with locked_disk(disk, writing=True):
        stamp, raw = commit(p, backup, report)
    tool("udevadm", "settle", "--timeout=20")
    after, new_stamp, new_raw = snapshot(disk, number)
    expected = bytearray(raw)
    if p.get("mbr"):
        pos = (number-1)*16
        expected[pos+5:pos+8] = new_raw[pos+5:pos+8]  # sfdisk updates the end CHS.
        struct.pack_into("<I", expected, pos+12, p["new_count"])
    else:
        struct.pack_into("<Q", expected, (number - 1) * 128 + 40, p["start"] + p["new_count"] - 1)
    require(new_stamp == stamp and new_raw == expected and after["count"] == p["new_count"]
            and all(v == p[k] for k, v in after.items() if k not in {"count", "layout"}),
            "Partition readback failed. Stop and inspect.")
    require(filesystem(p["node"]) == (p["fs"], p["fsuuid"]), "Volume readback failed.")
    if p["fs"] == "ntfs":
        ntfs_fit(p["node"], p["new_count"] * p["sector"], p["sector"])
        tool("ntfsfix", "--no-action", p["node"])
    else:
        tool("e2fsck", "-fn", p["node"])
    save(backup / "verified.json", after)
    report("Verified partition map, filesystem and kernel.")

    if p["fs"] == "ntfs":
        report("Let the scheduled disk check finish the next time Windows starts.")
    return after
