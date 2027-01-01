"""Exercise the shared desktop through a real ARM64 guest and its UART."""
import json, os, shutil, socket, struct, subprocess, sys, tempfile, threading, time, wave
from pathlib import Path
from pi4 import guest, otg
from PIL import Image, ImageChops

out=Path(os.getenv("BUILD_DIR","build")).resolve()/"pi"
def run(tmp, card, expect, hid=None, extended=False, disk=None, ports=None,boot=None):
    log=Path(tmp)/"serial.log"
    log.write_text("")
    if ports is not None:
        dt=Path(tmp)/"qemu.dtb"
        def prop(node,name,value,kind="s"):
            subprocess.run(["fdtput","-t",kind,dt,"/soc/"+node,name,value],check=True)
        rtc="i2c@7e804000/rtc@68"
        prop("i2c@7e804000","status","okay")
        subprocess.run(["fdtput","-c",dt,"/soc/"+rtc],check=True)
        prop(rtc,"compatible","dallas,ds1338")
        prop(rtc,"reg","68","x")
        prop("spi@7e204000","status","okay")
        prop("spi@7e204000/spidev@0","compatible","jedec,spi-nor")
    opt=[] if not card else ["-drive",f"if=sd,format=raw,file={card}"]
    opt+=["-nic","user,id=lan,restrict=on" if extended else "none"]
    if extended and (disk or card):
        # The 640x480 default already fits below the lowest selectable scale.
        opt+=["-global","bcm2835-fb.xres=1024","-global","bcm2835-fb.yres=768"]
    if ports:
        opt+=["-device","ds1338,bus=i2c-bus.1,address=0x68","-rtc","base=2026-04-05T13:37:00",
              "-device","m25p80,bus=spi"]
    if extended:
        audio=Path(tmp)/"usb.wav"
        stick=Path(tmp)/"usb.fat"
        subprocess.run(["mkfs.fat","-C","-F16",str(stick),"16384"],check=True,stdout=subprocess.DEVNULL)
        opt+=["-drive",f"if=none,file={stick},id=stick,format=raw,readonly=on",
              "-device","qemu-xhci,id=x,bus=pcie.1,msi=off,msix=off",
              "-audiodev",f"wav,id=sound,path={audio},out.frequency=48000",
              "-device","usb-audio,bus=x.0,audiodev=sound,id=headset",
              "-device","usb-kbd,id=k,bus=x.0","-device","usb-mouse,id=m,bus=x.0",
              "-device","usb-storage,drive=stick,bus=x.0"]
        if disk:
            opt+=["-drive",f"if=none,file={disk},id=workspace,format=raw",
                  "-device","usb-storage,drive=workspace,bus=x.0,id=system"]
    elif hid:opt+=["-device",f"usb-{hid},bus=usb-bus.0,port=1,id=hid"]
    with subprocess.Popen([*(boot or cmd),*opt,"-display","none","-chardev",f"socket,id=uart,path={tmp}/uart,server=on,wait=on,logfile={log}",
        "-serial","chardev:uart",
        "-qmp","stdio"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True) as vm:
        try:
            uart=socket.socket(socket.AF_UNIX)
            def q(cmd, **args):
                print(json.dumps(dict(execute=cmd,arguments=args)),file=vm.stdin,flush=True)
                for line in vm.stdout:
                    response=json.loads(line)
                    if "error" in response: raise RuntimeError(response)
                    if "return" in response: return response["return"]
                raise RuntimeError("VM stopped")
            for _ in range(100):
                try:
                    uart.connect(tmp+"/uart")
                    break
                except (FileNotFoundError,ConnectionRefusedError):time.sleep(.03)
            # Drain the UART as the log is written. QEMU can otherwise block on
            # the socket during repeated cable and device changes.
            def drain():
                try:
                    while uart.recv(4096):pass
                except ConnectionError:pass
            threading.Thread(target=drain,daemon=True).start()
            assert "QMP" in json.loads(vm.stdout.readline())
            q("qmp_capabilities")
            for _ in range(200):
                data=log.read_text(errors="replace") if log.exists() else ""
                if "Desktop ready" in data:break
                time.sleep(.1)
            print(data)
            assert expect in data and "Desktop ready" in data and "Offscreen desktop" not in data
            def wait_for(phrase,count=1):
                for _ in range(120):
                    if log.read_text().count(phrase)>=count:return
                    time.sleep(.05)
                raise AssertionError((phrase,log.read_text()))
            if extended:
                wait_for("PCIe xHCI detected")
                wait_for("Thermal sensor ready")
                print("PASS PCIe xHCI discovery and thermal sensor")
                wait_for("IPv4 transport ready")
                # Two DHCP replies per lease. Cross both 32-entry ring boundaries.
                for i in range(1,18):
                    q("set_link",name="lan",up=False)
                    wait_for("Ethernet link down",i)
                    q("set_link",name="lan",up=True)
                    wait_for("IPv4 transport ready",i+1)
                assert "SSH listening" not in log.read_text()
                print("PASS GENET DHCP, keyless TCP/UDP, 17 cable cycles and DMA ring wrap")
            def snap(name,keys=b""):
                if keys:uart.sendall(keys)
                time.sleep(.5)
                path=out/(name+".png")
                q("screendump",filename=str(path),format="png")
                with Image.open(path) as im:return im.convert("RGB")
            if extended:
                wait_for("xHCI online")
                wait_for("USB audio ready")
                wait_for("USB storage mounted")
                print("PASS read-only xHCI FAT volume mounted")
                wait_for("USB mouse ready")
                wait_for("USB keyboard ready")
                q("device_del",id="k")
                time.sleep(.4)
                q("device_add",driver="usb-kbd",id="replacement",bus="x.0")
                wait_for("USB keyboard ready",2)
                print("PASS xHCI keyboard unplug and reattach")
            elif hid:
                prompt="USB keyboard ready" if hid=="kbd" else "USB mouse ready"
                wait_for(prompt)
            def send(keys):
                for key in keys:
                    q("human-monitor-command",**{"command-line":"sendkey "+key+" 40"})
                    time.sleep(.15)
            if ports is not None:
                wait_for("Activity LED ready")
                wait_for("I2C clock ready" if ports else "I2C clock unavailable")
                wait_for("SPI NOR 202014" if ports else "SPI device unavailable")
                time.sleep(1.1)
                print("PASS I2C RTC and SPI flash ID" if ports else "PASS missing header devices")
            desktop=snap("clock" if ports else "desktop")
            if extended:
                q("human-monitor-command",**{"command-line":"mouse_move 60 20"})
                mouse=snap("xhci-pointer")
                w,h=desktop.size
                assert ImageChops.difference(desktop,mouse).crop((w//2-10,h//2-10,w//2+130,h//2+80)).getbbox()
                print("PASS xHCI pointer")
                send(["f5"]+["down"]*6+["spc"])
                snap("audio")
                q("device_del",id="headset")
                send(["esc"])
            if hid=="mouse":
                q("human-monitor-command",**{"command-line":"mouse_move 60 20"})
                mouse=snap("mouse")
                assert ImageChops.difference(desktop,mouse).crop((0,0,320,200)).getbbox()
                print("PASS USB pointer")
                return
            if hid:send(["f7"])
            note=snap("notepad",b"" if hid else b"\x07")
            if hid:send("hello")
            edit=snap("edit",b"" if hid else b"hello")
            assert ImageChops.difference(note,desktop).getbbox(),"F7 did not open Notepad"
            assert ImageChops.difference(edit,note).getbbox(),"Text did not change"
            if hid:send(["ctrl-s","ret"])
            snap("saved",b"" if hid else b"\x13\r")
            print("PASS Notepad input through", "USB" if hid else "UART")
            if extended and (disk or card):
                send(["f6","down","minus","esc"])
                time.sleep(1)
        finally:
            vm.terminate()
            try:vm.wait(3)
            except subprocess.TimeoutExpired:
                vm.kill()
                vm.wait()
            uart.close()
    if extended:
        with wave.open(str(audio)) as wav:
            assert wav.getframerate()==48000 and wav.getnchannels()==2
            assert any(wav.readframes(wav.getnframes())),"No USB audio samples"
        print("PASS USB audio playback at 48 kHz")
with tempfile.TemporaryDirectory() as tmp:
    # Boot from the actual FAT partition in either product. Firmware is
    # outside the emulator, so pass its command line and DT explicitly.
    usb=len(sys.argv)>1 and sys.argv[1]=="--usb"
    installed=usb or (len(sys.argv)>1 and sys.argv[1]=="--sd")
    live=len(sys.argv)>1 and not installed
    source=Path(sys.argv[-1]).resolve() if len(sys.argv)>1 else out/"NativeOS-Pi4.img"
    cmd=guest(source,tmp,live,usb)
    if installed:
        disk=Path(tmp)/"system.img"
        shutil.copyfile(source,disk)
        if usb:run(tmp,None,"USB workspace ready","kbd",True,disk)
        else:run(tmp,disk,"SD workspace ready","kbd",True)
        read=["mtype","-i",f"{disk}@@{65<<20}"]
        text=subprocess.check_output(read+["::workspace/Documents/Untitled.txt"])
        assert text==b"hello",text
        saved=subprocess.check_output(read+["::workspace/.native-settings.0"])
        assert struct.unpack_from("<IIII",saved,16)==(0x2711,1,75,1)
        print("PASS installed Pi 4 scale and workspace saved with only the target attached")
        sys.exit(0)
    extended=os.getenv("PI_TEST_EXTENDED")=="1"
    if live:
        # Attach the ISO as a power-of-two SD image on a disposable copy.
        disk=Path(tmp)/"live.img"
        shutil.copyfile(source,disk)
        with disk.open("r+b") as f:f.truncate(1<<(source.stat().st_size-1).bit_length())
        if not extended:
            otg(tmp)
        run(tmp,disk,"RAM workspace ready","kbd",extended)
        print("PASS Pi 4 Live from hybrid ISO")
        sys.exit(0)
    run(tmp,None,"RAM workspace ready")
    if extended:
        assert "Framebuffer DMA complete" in (Path(tmp)/"serial.log").read_text()
        with Image.open(out/"desktop.png") as im: accelerated=im.convert("RGB")
        with tempfile.TemporaryDirectory() as cpu:
            fallback=guest(source,cpu,False)
            subprocess.run(["fdtput","-t","x",Path(cpu)/"qemu.dtb","/soc/dma-controller@7e007000",
                            "brcm,dma-channel-mask","0"],check=True)
            run(cpu,None,"RAM workspace ready",boot=fallback)
            assert "Framebuffer DMA" not in (Path(cpu)/"serial.log").read_text()
            with Image.open(out/"desktop.png") as im:
                assert not ImageChops.difference(accelerated,im.convert("RGB")).getbbox()
        print("PASS identical Pi desktop with and without a DMA channel")
    card=Path(tmp)/"card.img"
    shutil.copyfile(out/"NativeOS-Pi4.img",card)
    otg(tmp)
    run(tmp,None,"RAM workspace ready","mouse")
    # A plausible FAT32 layout without our marker must stay untouched.
    with card.open("r+b") as f:
        f.seek(384)
        f.write(b"X")
    run(tmp,card,"RAM workspace ready")
    disk=f"{card}@@{65<<20}"
    directory=subprocess.check_output(["mdir","-i",disk,"::workspace"])
    assert b"Documents" not in directory and b"Untitled" not in directory
    print("PASS unrecognised card stayed unmounted")
    shutil.copyfile(out/"NativeOS-Pi4.img",card)
    if extended:run(tmp,None,"RAM workspace ready","kbd")
    run(tmp,card,"SD workspace ready","kbd",extended)
    text=subprocess.check_output(["mtype","-i",disk,"::workspace/Documents/Untitled.txt"])
    assert text==b"hello",text
    print("PASS file saved to the emulated microSD card")
    if extended:
        # The original USB disk is absent. An unrelated FAT stick must
        # remain external when the boot job reaches its deadline.
        with tempfile.TemporaryDirectory() as missing:
            cmd=guest(source,missing,False)
            cmd[cmd.index("-append")+1]="native.workspace=usb-0123456789abcdef"
            run(missing,None,"USB workspace unavailable, using RAM","kbd",True)
            print("PASS missing USB workspace falls back to RAM with another stick present")
        for present in (True,False):
            with tempfile.TemporaryDirectory() as header:
                cmd=guest(source,header,False)
                run(header,None,"RAM workspace ready",ports=present)
