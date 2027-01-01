"""Generic Arm virt only. Exercise the real desktop and USB host engine on emulated buses."""
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time
from virt_usb import add_host

mixed = "--mixed" in sys.argv
fanout = "--fanout" in sys.argv
hubs = fanout or "--hubs" in sys.argv
ohci = hubs or mixed or "--ohci" in sys.argv
image = Path(sys.argv[1]).resolve()
base = ["qemu-system-aarch64", "-cpu", "cortex-a76", "-m", "256", "-smp", "8",
        "-display", "none", "-nic", "none"]
machine = "virt,highmem=off,gic-version=3"

def wait_for(text):
    end = time.monotonic() + (30 if fanout else 10)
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

def second_screen():
    qmp("pmemsave",val=0x49000000,size=3264*600,filename=str(tmp/"secondary"))
    data=(tmp/"secondary").read_bytes()
    assert len(data)==3264*600 and any(data)
    assert all(not any(data[j+3200:j+3264]) for j in range(0,len(data),3264))
    return data

def prop(node, name, kind, *values):
    subprocess.run(["fdtput","-t",kind,tree,node,name,*values],check=True)

with tempfile.TemporaryDirectory() as folder:
    tmp = Path(folder)
    log, tree = tmp/"serial", tmp/"virt.dtb"
    subprocess.run(base+["-M",machine+",dumpdtb="+str(tree)],check=True)
    # Add the smaller head first. fdtput prepends siblings.
    if not ohci:
        extra="/chosen/framebuffer@49000000"
        subprocess.run(["fdtput","-c",tree,extra],check=True)
        prop(extra,"compatible","s","simple-framebuffer")
        prop(extra,"reg","x","0","49000000","0","200000")
        for key,value in (("width","800"),("height","600"),("stride","3264")):
            prop(extra,key,"i",value)
        prop(extra,"format","s","x8r8g8b8")
        prop(extra,"status","s","disabled")
    fb = "/chosen/framebuffer@48000000"
    subprocess.run(["fdtput","-c",tree,fb],check=True)
    prop(fb,"compatible","s","simple-framebuffer")
    prop(fb,"reg","x","0","48000000","0","300000")
    for key,value in (("width","1024"),("height","768"),("stride","4096")):
        prop(fb,key,"i",value)
    prop(fb,"format","s","x8r8g8b8")
    # Boot once without any display or PCI host. The RAM desktop must still start.
    prop(fb,"status","s","disabled")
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
    if ohci:
        devices=["-device","pci-ohci,addr=3,id=host","-device","usb-kbd,bus=host.0,id=kbd",
                 "-device","usb-mouse,bus=host.0,id=mouse"]
        if hubs:
            devices=["-device","pci-ohci,addr=3,id=host",
                     "-device","usb-hub,bus=host.0,port=1,id=root,port-power=on",
                     "-device","usb-hub,bus=host.0,port=1.4,id=branch",
                     "-device","usb-kbd,bus=host.0,port=1.4.8,id=kbd",
                     "-device","usb-mouse,bus=host.0,port=1.2,id=mouse"]
        if fanout:
            for j in (1,3):
                devices+=["-device",f"usb-hub,bus=host.0,port=1.{j},id=extra{j}"]
                for k in range(1,8):
                    devices+=["-device",f"usb-mouse,bus=host.0,port=1.{j}.{k},id=mouse{j}{k}"]
        if mixed:
            add_host(tree,1)
            devices+=["-device","qemu-xhci,addr=1,id=other"]
    else:
        add_host(tree,1)
        prop(extra,"status","s","okay")
        add_host(tree,2)
        devices=["-device","qemu-xhci,addr=1,id=host","-device","usb-kbd,bus=host.0,id=kbd",
                 "-device","qemu-xhci,addr=2,id=other","-device","usb-mouse,bus=other.0,id=mouse"]
    with log.open("wb") as out, socket.socket(socket.AF_UNIX) as control:
        control.settimeout(8)
        vm = subprocess.Popen(base+["-M",machine,"-kernel",image,"-dtb",tree,"-serial","stdio",
            *devices,"-qmp",f"unix:{tmp}/qmp,server=on,wait=off"],
            stdin=subprocess.PIPE,stdout=out)
        try:
            wait_for("Desktop ready")
            ready="OHCI keyboard ready" if ohci else "USB keyboard ready"
            wait_for(ready)
            if fanout:
                assert log.read_text().count("OHCI hub ready")==4 and log.read_text().count("OHCI mouse ready")==15
            elif hubs:assert log.read_text().count("OHCI hub ready")==2
            if ohci:wait_for("OHCI mouse ready")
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
            # IRQ bitmap covers slots 1 and 2 (xHCI) and 3 (OHCI).
            mask=5 if mixed else 4 if ohci else 3
            wait_for(f"CPU 01234567 timer 1 usb {mask}")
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
            print("PASS keyboard opens Notepad and updates the shared framebuffer")
            if not ohci:
                other=second_screen()
                for _ in range(7):
                    qmp("input-send-event",events=[{"type":"rel","data":{"axis":"x","value":100}}])
                    time.sleep(.08)
                time.sleep(.4)
                assert other!=second_screen()
                print("PASS dual ARM scanouts, unequal sizes, pitch guards and pointer crossing")
            if fanout:
                print("PASS OHCI 19 devices with keyboard transfers in extended DMA space")
                sys.exit(0)
            if ohci:
                before=frame()
                qmp("input-send-event",events=[{"type":"rel","data":{"axis":"x","value":80}}])
                time.sleep(.4)
                assert frame()!=before
                qmp("input-send-event",events=[{"type":"key","data":{"down":True,"key":{"type":"qcode","data":"c"}}}])
                time.sleep(.25)
                held=frame()
                time.sleep(.45)
                assert frame()!=held
            qmp("device_del",id="branch" if hubs else "kbd")
            time.sleep(.6)
            if ohci:
                wait_for("OHCI detached")
                before=frame()
                time.sleep(.45)
                assert sum(a!=b for a,b in zip(before[:-1024*48*4],frame()))<200
            dest="host.0" if ohci and not mixed else "other.0"
            if hubs:
                wait_for("OHCI hub detached")
                before=frame()
                qmp("input-send-event",events=[{"type":"rel","data":{"axis":"x","value":-70}}])
                time.sleep(.4)
                assert frame()[:-1024*48*4]!=before[:-1024*48*4]
                qmp("device_add",driver="usb-hub",bus=dest,port="1.4",id="newhub")
                time.sleep(.5)
                qmp("device_add",driver="usb-kbd",bus=dest,port="1.4.8",id="replacement")
            else:qmp("device_add",driver="usb-kbd",bus=dest,id="replacement")
            time.sleep(1.0)
            if mixed:wait_for("USB keyboard ready")
            else:assert log.read_text().count(ready)>=2,log.read_text()
            before = frame()
            qmp("send-key",keys=[{"type":"qcode","data":"b"}])
            time.sleep(.4)
            assert frame()!=before
            if mixed:print("PASS OHCI and xHCI interrupts, unplug from OHCI and resume on xHCI")
            elif hubs:print("PASS OHCI nested hubs, last port, keyboard repeat release, sibling mouse and branch replacement")
            elif ohci:print("PASS OHCI mouse, keyboard detach and reattach")
            else:print("PASS USB keyboard moved between independent xHCI hosts with both IRQs active")
        finally:
            vm.terminate()
            vm.wait(timeout=6)
