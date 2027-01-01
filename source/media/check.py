#!/usr/bin/env python3
"""Boot the production ISO as CD and USB. Use only throwaway QEMU files."""
import argparse
import os
import pathlib
import shutil
import subprocess
import tempfile
import time

from guest import Guest as MediaGuest, MiB, digest

parser = argparse.ArgumentParser()
parser.add_argument("image", type=pathlib.Path)
parser.add_argument("--screens", type=pathlib.Path)
parser.add_argument("--power-only", action="store_true", help="Check Live power controls and exit")
args = parser.parse_args()
iso = args.image.resolve(strict=True)
assert iso.is_file() and iso.suffix.lower() == ".iso"
if args.screens:
    args.screens.mkdir(parents=True, exist_ok=True)

def run(*parts):
    return subprocess.run(parts, check=True, stdout=subprocess.PIPE).stdout

class Guest(MediaGuest):
    def __init__(self, root, disk, medium, boot_media=iso, *, sata=False, reuse_vars=False, sector=512, usb_target=False):
        super().__init__(root,disk,medium,boot_media,sata=sata,reuse_vars=reuse_vars,sector=sector,usb_target=usb_target,
                         screens=args.screens,capture="png" if args.screens else "ppm")

    def open_store(self):
        self.key("meta_l",*(["down"]*7),"ret")
        time.sleep(.35)
        self.screen(self.medium+"-store")
    def app_cycle(self):
        self.open_store()
        self.key("i")
        time.sleep(.65)
        self.screen(self.medium+"-upgrade")
        self.key("ret")
        time.sleep(.45)
        start=self.screen(self.medium+"-elapsed")
        time.sleep(1.2)
        assert start!=self.screen(self.medium+"-elapsed2"), "Elapsed did not redraw"
        self.key("ctrl-w","up","up","i")
        time.sleep(.6)
        self.screen(self.medium+"-audio")
        self.key("up","up","i")
        time.sleep(.65)
        self.key("ret","f5")
        time.sleep(.4)
        self.screen(self.medium+"-counter")
        self.key("ret","alt-r","down","ret")
        time.sleep(2)
        self.screen(self.medium+"-tinycc")
        self.key("ret","alt-r","down","down","ret")
        time.sleep(2)
        self.screen(self.medium+"-x64")
        # Dismiss the run result and explicitly discard the unsaved sample.
        self.key("ret","ctrl-w","ret")
        if self.medium=="live":
            self.key("f3",*"app","spc",*"example","ret")
            time.sleep(1.2)
            self.screen("live-sandbox")
            self.key("spc","esc")
            self.key("f3",*"app","spc","c","ret")
            self.screen("live-c-source")
            self.key("alt-r","down","down","ret")
            time.sleep(2)
            running=self.screen("live-c-window")
            self.key("spc")
            time.sleep(.45)
            assert running!=self.screen("live-c-paused"), "C window ignored Space"
            self.key("ret")
            time.sleep(.45)
            self.screen("live-c-restarted")
            self.key("esc","ctrl-w","ret")
    def quit(self):
        self.call("quit")
        assert self.q.wait(timeout=10)==0

class PreparedDisk:
    """The install and update tests share the same occupied neighbour."""
    def __init__(self, root):
        self.disk = root / "test.img"
        self.fs = root / "target.img"
        self.volume = f"{self.disk}@@{MiB}"
        with self.disk.open("xb") as disk:
            disk.truncate(128 * MiB)
        run("sgdisk", "-o", "-n", "1:2048:+96M", "-t", "1:ef00", "-n", "2:0:+16M",
            "-t", "2:0700", str(self.disk))
        with self.fs.open("xb") as image:
            image.truncate(96 * MiB)
        run("mkfs.fat", "-F32", "-n", "NATIVEOS", str(self.fs))
        with self.disk.open("r+b") as disk, self.fs.open("rb") as image:
            disk.seek(MiB)
            shutil.copyfileobj(image, disk)
            disk.write(b"CANARY" * 100000)
        self.edges = self.edge_hashes()

    def edge_hashes(self):
        return digest(self.disk, 0, MiB), digest(self.disk, 97 * MiB)

    def verify(self):
        assert self.edge_hashes() == self.edges
        run("sgdisk", "-v", str(self.disk))
        with self.disk.open("rb") as disk, self.fs.open("wb") as image:
            disk.seek(MiB)
            for _ in range(96):
                image.write(disk.read(MiB))
        run("fsck.fat", "-n", str(self.fs))


def check(root):
    target = PreparedDisk(root)
    disk, vol = target.disk, target.volume
    before = digest(disk)
    with Guest(root,disk,"live") as g:
        g.menu()
        g.screen("chooser")
        g.key("ret")
        g.desktop()
        # Enter defaults to Cancel. The other Windows key must still open
        # Start for the confirmed guest shutdown.
        g.key("meta_l","end","ret","ret")
        time.sleep(.6)
        assert g.q.poll() is None, "Default power choice shut down the VM"
        if not args.power_only:
            g.app_cycle()
        g.shutdown()
    assert digest(disk)==before
    print("PASS Live CD, both Windows keys, default cancel, shutdown and unchanged internal disk",flush=True)
    if args.power_only:
        return
    with Guest(root,disk,"usb") as g:
        g.select_install()
        g.key("esc")
        g.expect("Cancelled.")
        g.quit()
    assert digest(disk)==before
    with Guest(root,disk,"usb") as g:
        g.menu()
        g.key("ret")
        g.desktop()
        g.shutdown()
    assert digest(disk)==before
    print("PASS USB boot, cancelled install, Live shutdown and zero internal changes",flush=True)
    with Guest(root,disk,"install") as g:
        g.select_install()
        g.screen("confirm")
        g.key(*"install")
        g.expect("Install verified",timeout=45)
        g.screen("installed-ok")
        g.quit()
    config = run("mtype","-i",vol,"::boot/limine.conf")
    assert b"protocol: multiboot2" in config and b"volume.bin" in config
    assert b"host.efi" not in run("mdir","-b","-s","-i",vol,"::EFI").lower()
    assert run("mtype","-i",vol,"::workspace/native.cat")==pathlib.Path("packages/seed/native.cat").read_bytes()
    assert len(run("mtype","-i",vol,"::boot/volume.bin"))==72
    print("PASS Limine configuration, catalogue and partition profile read back",flush=True)
    before=digest(disk)
    with Guest(root,disk,"occupied") as g:
        g.maintenance()
        g.key("i")
        g.expect("No eligible target",90)
        g.quit()
    assert digest(disk)==before
    print("PASS existing installation refused without disk changes",flush=True)
    with Guest(root,disk,"installed") as g:
        g.desktop()
        g.app_cycle()
        g.shutdown()
    folder="::workspace/.native-apps/tinycc/"
    compiler=run("mtype","-i",vol,folder+"compiler.pkg")
    assert compiler
    # Compare with the distribution object. The local compiler can generate
    # different valid code for the same source.
    seed=pathlib.Path("packages/seed/native.cat").read_bytes()
    assert seed[:8]==b"NCATv3\r\n" and int.from_bytes(seed[12:16],"little")==4
    offset=416
    for i,name in enumerate(("elapsed/v2/elapsed.o","counter/v1/counter.c",
                             "alc255/v1/preview.dat","hdafilter/v1/preview.haf")):
        end=offset+int.from_bytes(seed[76+i*80:80+i*80],"little")
        assert offset<end<=len(seed)
        content=seed[offset:end]
        assert run("mtype","-i",vol,"::workspace/.native-apps/"+name)==content
        offset=end
    assert offset==len(seed)
    print("PASS four installed packages including the automatic filter dependency match the catalogue",flush=True)
    with Guest(root,disk,"installed") as g:
        g.desktop()
        g.open_store()
        g.key("ret")
        time.sleep(1.25)
        g.screen("reopened")
        g.key("ctrl-w","up","delete")
        time.sleep(.5)
        g.screen("tinycc-removed")
        g.shutdown()
    # Check the actual volume again *after* a full boot with no Store action.
    with Guest(root,disk,"installed") as g:
        g.desktop()
        g.shutdown()
    assert not run("mdir","-b","-i",vol,folder).strip()
    with Guest(root,disk,"installed") as g:
        g.desktop()
        g.open_store()
        g.key("up","i")
        time.sleep(1.5)
        g.screen("tinycc-restored")
        g.shutdown()
    assert run("mtype","-i",vol,folder+"compiler.pkg")==compiler
    print("PASS TinyCC removal survives cold boot and offline reinstall matches exactly",flush=True)
    target.verify()
    print("PASS boot from installed NVMe, desktop, shutdown and untouched neighboring partition",flush=True)

if __name__=="__main__":
    with tempfile.TemporaryDirectory() as root:
        check(pathlib.Path(root))
