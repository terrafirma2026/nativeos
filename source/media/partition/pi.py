"""Install the shared Pi boot files directly onto the selected drive."""
import fcntl
import os
from pathlib import Path
import struct
import uuid

from resize import MIB, fat_cluster, hardware, require, tool


DATA = 65 * MIB


def publish(f, boot, transport, sectors, *, orange=False):
    size = f.seek(0, os.SEEK_END)
    require(128*MIB <= sectors*512 <= size-DATA and size <= 1 << 41,
            "Workspace outside the Pi drive.")
    files = ("boot.scr", "opi5plus/native.img") if orange else ("config.txt", "kernel8.img")
    require(transport in (("nvme","emmc","sd","usb") if orange else ("sd","usb")), "Unsupported installation drive.")
    require(all((boot/name).is_file() and (boot/name).stat().st_size for name in files),
            "Missing board boot files.")

    # Two primary FAT32 LBA partitions. Publish the MBR last.
    mbr = bytearray(512)
    mbr[384:398] = b"NativeOS Pi v1"
    ident = uuid.uuid4()
    mbr[440:444] = ident.bytes[:4]
    workspace = "sd"
    if orange or transport != "sd":
        mbr[400:416] = ident.hex[:16].encode()
        workspace = transport + "-" + ident.hex[:16]
    first = MIB//512
    data = DATA//512
    chs = b"\xfe\xff\xff"
    struct.pack_into("<B3sB3sII", mbr, 446, 128, chs, 12, chs, first, data-first)
    struct.pack_into("<B3sB3sII", mbr, 462, 0, chs, 12, chs, data, sectors)
    mbr[510:] = b"\x55\xaa"

    fd = f.fileno()

    def write(offset, block):
        require(os.pwrite(fd, block, offset) == len(block), "Short write. Installation incomplete.")

    # Clear previous partition metadata, including the backup GPT.
    write(0, bytes(MIB))
    write(size-33*512, bytes(33*512))
    os.fsync(fd)

    def format_at(start, count, label):
        # Keep using the locked disk even if its device name is reused.
        path = f"/proc/{os.getpid()}/fd/{fd}@@{start*512}"
        tool("mformat", "-i", path, "-F", "-v", label, "-H", start,
             "-T", count, "-c", fat_cluster(count, 512), "::")
        b = os.pread(fd, 512, start*512)
        require(len(b) == 512 and b[71:82].rstrip() == label.encode() and
                struct.unpack_from("<I", b, 32)[0] == count, "Wrong Pi filesystem geometry.")
        return path

    system = format_at(first, data-first, "NATIVEBOOT")
    tool("mcopy", "-si", system, *sorted(boot.iterdir()), "::/")
    name = "opi5plus/workspace.env" if orange else "cmdline.txt"
    args = ("bootargs=" if orange else "") + f"native.workspace={workspace}\n"
    tool("mcopy", "-i", system, "-", "::"+name, stdin=args)
    require(tool("mtype", "-i", system, "::"+name).strip()==args.strip(), "Workspace selection missing.")
    volume = format_at(data, sectors, "NATIVEPI")
    tool("mmd", "-i", volume, "::workspace")
    os.fsync(fd)
    write(0, mbr)
    os.fsync(fd)


def install(info, parts, sectors, *, orange=False):
    path=info["path"]
    require(hardware(path,board="OPI5PLUS" if orange else "PI4")==(info,parts),"Drive changed. Rescan.")
    with os.fdopen(os.open(path,os.O_RDWR|os.O_EXCL|os.O_NOFOLLOW),"r+b",buffering=0) as f:
        fcntl.flock(f,fcntl.LOCK_EX|fcntl.LOCK_NB)
        dev=os.fstat(f.fileno()).st_rdev
        seq=Path("/sys/dev/block",info["maj:min"],"diskseq")
        require(f"{os.major(dev)}:{os.minor(dev)}"==info["maj:min"] and
                seq.read_text().strip()==info["diskseq"] and
                f.seek(0,os.SEEK_END)==info["size"] and info["size"]>=256*MIB,
                "Drive changed. Rescan.")
        publish(f, Path("/system/orange" if orange else "/system/boot"), info["transport"], sectors, orange=orange)
