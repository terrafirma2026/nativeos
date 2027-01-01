"""Generic Arm virt only. Exercise the real desktop and xHCI engine on emulated buses."""
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

image = Path(sys.argv[1]).resolve()
base = ["qemu-system-aarch64", "-cpu", "cortex-a76", "-m", "256", "-smp", "8",
        "-display", "none", "-nic", "none"]
machine = "virt,highmem=off,gic-version=3"

def wait_for(text):
    end = time.monotonic() + 10
    while time.monotonic() < end:
        if text in log.read_text():
            return
        if vm.poll() is not None:
            break
        time.sleep(.04)
    raise AssertionError((text, log.read_text()))

def qmp(cmd, **args):
    control.sendall(json.dumps({"execute": cmd,"arguments": args}).encode()+b"\n")
    while True:
        msg = json.loads(reader.readline())
        if "event" in msg:
            continue
        assert "return" in msg, msg
        return msg["return"]

def frame():
    qmp("pmemsave",val=0x48000000,size=1024*768*4,filename=str(tmp/"frame"))
    return (tmp/"frame").read_bytes()

def prop(node, name, kind, *values):
    subprocess.run(["fdtput","-t",kind,tree,node,name,*values],check=True)

with tempfile.TemporaryDirectory() as folder:
    tmp = Path(folder)
    log, tree = tmp/"serial", tmp/"virt.dtb"
    subprocess.run(base+["-M",machine+",dumpdtb="+str(tree)],check=True)
    fb, usb = "/chosen/framebuffer@48000000", "/usb@10000000"
    subprocess.run(["fdtput","-c",tree,fb,usb],check=True)
    prop(fb,"compatible","s","simple-framebuffer")
    prop(fb,"reg","x","0","48000000","0","300000")
    for key,value in (("width","1024"),("height","768"),("stride","4096")):
        prop(fb,key,"i",value)
    prop(fb,"format","s","x8r8g8b8")
    # Map the QEMU PCI BAR as a platform xHCI controller. No DWC3 PHY is emulated.
    prop(usb,"compatible","s","rockchip,rk3588-dwc3")
    prop(usb,"dr_mode","s","host")
    prop(usb,"reg","x","0","10000000","0","10000")
    prop(usb,"interrupts","x","0","4","4")
    # Boot once without any display or PCI host. The RAM desktop must still start.
    prop(fb,"status","s","disabled")
    prop(usb,"status","s","disabled")
    with log.open("wb") as out:
        vm = subprocess.Popen(base+["-M",machine,"-kernel",image,"-dtb",tree,"-serial","stdio"],
                              stdin=subprocess.PIPE,stdout=out)
        try:
            wait_for("Offscreen desktop")
            wait_for("Desktop ready")
            print("PASS headless desktop without USB or firmware display")
        finally:
            vm.terminate()
            vm.wait(timeout=6)
    prop(fb,"status","s","okay")
    prop(usb,"status","s","okay")
    with log.open("wb") as out, socket.socket(socket.AF_UNIX) as control:
        control.settimeout(8)
        vm = subprocess.Popen(base+["-M",machine,"-kernel",image,"-dtb",tree,"-serial","stdio",
            "-device","qemu-xhci,addr=1,id=host","-device","usb-kbd,bus=host.0,id=kbd",
            "-device","usb-mouse,bus=host.0,id=mouse","-qmp",f"unix:{tmp}/qmp,server=on,wait=off"],
            stdin=subprocess.PIPE,stdout=out)
        try:
            wait_for("Desktop ready")
            wait_for("USB keyboard ready")
            assert "Offscreen" not in log.read_text() and "RAM workspace ready" in log.read_text()
            control.connect(str(tmp/"qmp"))
            reader = control.makefile("rb")
            assert "QMP" in json.loads(reader.readline())
            qmp("qmp_capabilities")
            vm.stdin.write(b"\x14")
            vm.stdin.flush()
            wait_for("CPU 0+++++++")
            time.sleep(1.2)
            vm.stdin.write(b"\x14")
            vm.stdin.flush()
            wait_for("CPU 01234567 timer 1 usb 1")
            print("PASS eight cores, PSCI, worker SGIs, one-shot timer and UART/USB IRQs")
            desktop = frame()
            assert len(set(desktop))>16
            qmp("send-key",keys=[{"type":"qcode","data":"f7"}])
            time.sleep(.6)
            edit = frame()
            assert sum(a!=b for a,b in zip(desktop,edit))>30000
            qmp("send-key",keys=[{"type":"qcode","data":"a"}])
            time.sleep(.4)
            assert frame()!=edit
            print("PASS xHCI keyboard opens Notepad and updates the shared framebuffer")
            qmp("device_del",id="kbd")
            time.sleep(.6)
            qmp("device_add",driver="usb-kbd",bus="host.0",id="replacement")
            time.sleep(1.0)
            assert log.read_text().count("USB keyboard ready")>=2,log.read_text()
            print("PASS USB hot plug")
        finally:
            vm.terminate()
            vm.wait(timeout=6)
