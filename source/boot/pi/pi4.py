"""Run the Pi 4 payload from NativeOS.iso in QEMU without a writable disk."""
from pathlib import Path
import argparse, struct, subprocess, tempfile

def guest(source, tmp, live=True, usb=False):
    tree=Path(tmp)/"qemu.dtb"
    with source.open("rb") as f:
        mbr=f.read(512)
    kind=0xef if live else 0x0c
    lbas=[struct.unpack_from("<I",mbr,i+8)[0] for i in range(446,510,16) if mbr[i+4]==kind]
    if not lbas or (live and len(lbas)!=1):raise ValueError("Missing NativeOS boot partition")
    boot=f"{source}@@{lbas[0]*512}"
    for name,dest in [("bcm2711-rpi-4-b.dtb",tree),("kernel8.img",Path(tmp)/"kernel8.img"),
                      ("cmdline.txt",Path(tmp)/"cmdline.txt")]:
        subprocess.run(["mcopy","-i",boot,"::"+name,dest],check=True)
    cmdline=(Path(tmp)/"cmdline.txt").read_text().strip()
    expected="native.workspace=ram" if live else "native.workspace=sd"
    if usb:expected="native.workspace=usb-"+mbr[400:416].decode("ascii")
    if cmdline!=expected:
        raise ValueError("Unexpected NativeOS workspace mode")
    # The emulator wires its card to the original SDHCI, not EMMC2.
    subprocess.run(["fdtput","-t","s",tree,"/aliases","mmc0","/soc/mmc@7e300000"],check=True)
    subprocess.run(["fdtput","-t","s",tree,"/soc/mmc@7e300000","status","okay"],check=True)
    return ["qemu-system-aarch64","-M","raspi4b","-kernel",Path(tmp)/"kernel8.img",
            "-dtb",tree,"-append",cmdline,"-no-reboot"]

def otg(tmp):
    subprocess.run(["fdtput","-t","s",Path(tmp)/"qemu.dtb","/soc/usb@7e980000","status","okay"],check=True)

if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("iso",type=Path)
    args=cli.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        cmd=guest(args.iso.resolve(),tmp)
        otg(tmp)
        subprocess.run(cmd+["-nic","none","-serial","stdio","-device","usb-kbd,bus=usb-bus.0,port=1"],check=True)
