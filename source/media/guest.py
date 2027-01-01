"""Shared disposable QEMU guest for the media tests."""
import hashlib
import json
import os
import shutil
import subprocess
import time

ovmf = os.environ.get("OVMF_CODE", "/usr/share/OVMF/OVMF_CODE_4M.fd")
variables = os.environ.get("OVMF_VARS", "/usr/share/OVMF/OVMF_VARS_4M.fd")
qdata = os.environ.get("QEMU_DATA", "/usr/share/qemu")
MiB = 1024 * 1024
def digest(path, pos=0, limit=None):
    h = hashlib.sha256()
    with open(path,"rb") as f:
        f.seek(pos)
        while limit is None or limit > 0:
            b = f.read(MiB if limit is None else min(MiB,limit))
            if not b:
                break
            h.update(b)
            if limit is not None:
                limit -= len(b)
    return h.digest()

class Guest:
    def __init__(self, root, disk, medium, boot_media, *, sata=False, reuse_vars=False,
                 screens=None, accel="tcg", wifi=None, capture="png", log=None, minimal=False, sector=512, usb_target=False, firmware="efi64", i686=False):
        self.firmware=firmware
        self.medium = medium
        debug = medium=="debug"
        self.serial = root / (medium + ".log")
        self.debugcon = root / (medium + ".debug")
        var = root / (medium + ".fd")
        if firmware != "bios":
            prefix = os.environ.get("OVMF32","/usr/share/OVMF/OVMF32")
            code, template = (prefix+"_CODE_4M.fd",prefix+"_VARS_4M.fd") if firmware=="efi32" else (ovmf,variables)
            if not reuse_vars:
                shutil.copyfile(template,var)
            else:
                assert var.is_file()
        self.screens = screens or root
        self.capture = capture
        # TCG can expose emulated SVM. Avoid launching nested KVM on it.
        cpu="host" if accel=="kvm" else ("max,svm=off" if debug else "max")
        if i686:
            cpu = "qemu32"
        cmd = ["qemu-system-x86_64","-L",qdata,"-machine","q35","-accel",accel,
               "-cpu",cpu,"-smp","4","-rtc","base=2027-01-01T00:00:00","-m","2048" if debug else "512",
               "-nic","user,model=e1000" if debug and not minimal else "none","-display","none",
               "-no-reboot","-debugcon","file:"+str(self.debugcon),"-serial","file:"+str(self.serial),"-qmp","stdio",
               "-device","qemu-xhci,id=x,addr=5","-device","usb-kbd,id=keyboard,bus=x.0,port=1",
               "-drive",f"if=none,format=raw,id=int,file={disk}",
               "-device","nvme,drive=int,serial=NativeTest,addr=7,bootindex=2"]
        if sata:
            cmd[-1] = "ide-hd,bus=ide.0,drive=int,bootindex=2"
        if usb_target:
            cmd[-1] = "usb-storage,bus=x.0,port=4,drive=int,bootindex=2"
        if sector != 512:
            cmd[-1] += f",logical_block_size={sector},physical_block_size={sector}"
        if minimal:
            cmd[cmd.index("q35")] = "q35,i8042=off"
        else:
            cmd += ["-device","usb-mouse,bus=x.0,port=2"]
        if firmware != "bios":
            cmd += ["-drive",f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive",f"if=pflash,unit=1,format=raw,file={var}"]
        if wifi:
            cmd += ["-device",f"vfio-pci,host={wifi},id=test-radio,rombar=0"]
        if os.environ.get("NATIVE_TEST_SECURE") == "1":
            cmd[cmd.index("q35")] = "q35,smm=on"
            cmd += ["-global","driver=cfi.pflash01,property=secure,value=on",
                    "-global","ICH9-LPC.disable_s3=1"]
        if medium == "usb":
            cmd += ["-drive",f"if=none,id=media,format=raw,readonly=on,file={boot_media}",
                    "-device","usb-storage,bus=x.0,port=3,drive=media,bootindex=1"]
        elif medium != "installed":
            cmd += ["-drive",f"if=none,media=cdrom,id=media,format=raw,readonly=on,file={boot_media}",
                    "-device","ide-cd,bus=ide.1,drive=media,bootindex=1"]
        self.q = subprocess.Popen(cmd, stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=log,text=True)
        try:
            if "QMP" not in json.loads(self.q.stdout.readline()):
                raise RuntimeError("Missing QMP greeting")
            self.call("qmp_capabilities")
        except BaseException:
            self.q.kill()
            self.q.wait()
            raise
    def __enter__(self):
        return self
    def __exit__(self, exc, *ignored):
        try:
            if exc and self.capture=="png":
                print(self.serial.read_text(errors="replace")[-1800:], flush=True)
                if self.q.poll() is None:
                    self.screen("failure-"+self.medium)
        finally:
            if self.q.poll() is None:
                self.q.kill()
            self.q.wait()
    def call(self, verb, **kw):
        self.q.stdin.write(json.dumps({"execute":verb,"arguments":kw})+"\n")
        self.q.stdin.flush()
        while True:
            reply = json.loads(self.q.stdout.readline())
            if "error" in reply:
                raise RuntimeError(reply)
            if "return" in reply:
                return reply["return"]
    def key(self,*keys):
        for name in keys:
            self.call("human-monitor-command",**{"command-line":"sendkey "+name+" 55"})
            time.sleep(.22)
    def menu(self):
        # OVMF announces the loader over UART. Limine paints its menu on GOP.
        if self.firmware != "bios":
            self.expect("starting Boot",45)
        time.sleep(2)
    def maintenance(self):
        self.menu()
        self.key("down","down","ret")
        self.expect("Install and maintenance",100)
    def expect(self,text,timeout=24,*,log=None):
        log=log or self.serial
        end=time.monotonic()+timeout
        while time.monotonic()<end and self.q.poll() is None:
            if text in log.read_text(errors="replace"):
                return
            time.sleep(.08)
        # A poweroff may finish between samples. Read the final serial bytes.
        if text not in log.read_text(errors="replace"):
            raise AssertionError(text)
    def screen(self,name):
        path=self.screens/(name+"."+self.capture)
        self.call("screendump",filename=str(path),format=self.capture)
        return digest(path)
    def select_install(self):
        self.maintenance()
        self.key("i")
        self.expect("Select an empty",90)
        self.key("1")
        self.expect("Type INSTALL")
    def desktop(self):
        self.expect("Desktop ready",60,log=self.debugcon)
        time.sleep(4)
        a=self.screen(self.medium)
        self.key("meta_l")
        time.sleep(.6)
        b=self.screen(self.medium+"-start")
        if a==b:
            raise AssertionError("Start menu unresponsive")
        self.key("esc")
    def shutdown(self):
        self.key("meta_r","end","ret","right","ret")
        assert self.q.wait(timeout=12)==0
        messages=[json.loads(line) for line in self.q.stdout]
        assert any(m.get("event")=="SHUTDOWN" and m["data"]["reason"]=="guest-shutdown" for m in messages)
