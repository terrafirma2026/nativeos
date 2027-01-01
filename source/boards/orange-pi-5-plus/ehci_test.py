"""Hot plug a removable test disk through QEMU's EHCI port after the desktop starts."""
from pathlib import Path
import json, socket, subprocess, sys, tempfile, time

def wait(text, count=1):
    end=time.monotonic()+10
    while time.monotonic()<end:
        if log.read_text().count(text)>=count:return
        if vm.poll() is not None:break
        time.sleep(.03)
    raise AssertionError((text,count,log.read_text()[-700:]))

def qmp(cmd, **args):
    conn.sendall(json.dumps({"execute":cmd,"arguments":args}).encode()+b"\n")
    # device_del acknowledges the request before QEMU releases the drive.
    # The matching event may arrive on either side of that acknowledgement.
    deleted=cmd!="device_del"
    ack=False
    while not (ack and deleted):
        reply=json.loads(reader.readline())
        if "event" in reply:
            if reply["event"]=="DEVICE_DELETED" and reply["data"].get("device")==args.get("id"):
                deleted=True
        else:
            assert "return" in reply,reply
            ack=True

with tempfile.TemporaryDirectory() as folder:
    tmp=Path(folder)
    drive=tmp/"disk.img"
    with drive.open("xb") as f:f.truncate(64<<20)
    subprocess.run(["mkfs.fat","-F","16",drive],check=True,stdout=subprocess.DEVNULL)
    log=tmp/"serial"
    cmd=["qemu-system-aarch64","-M","virt,highmem=off,gic-version=3","-cpu","cortex-a76",
         "-m","256M","-smp","8","-display","none","-nic","none","-serial","stdio","-monitor","none",
         "-kernel",sys.argv[1],"-qmp",f"unix:{tmp}/qmp,server=on,wait=off",
         "-device","usb-ehci,addr=5,id=eh","-blockdev",f"driver=file,filename={drive},node-name=rawfile",
         "-blockdev","driver=raw,file=rawfile,node-name=disk"]
    with log.open("wb") as out,socket.socket(socket.AF_UNIX) as conn,subprocess.Popen(
            cmd,stdin=subprocess.PIPE,stdout=out) as vm:
        try:
            wait("EHCI online")
            conn.settimeout(6)
            conn.connect(str(tmp/"qmp"))
            reader=conn.makefile("rb")
            assert "QMP" in json.loads(reader.readline())
            qmp("qmp_capabilities")
            for i in range(5):
                qmp("device_add",driver="usb-storage",bus="eh.0",port="1",drive="disk",id=f"disk{i}")
                wait("USB storage mounted",i+1)
                qmp("device_del",id=f"disk{i}")
                wait("EHCI detached",i+1)
            # Drop a replacement during debounce, then prove the next
            # attachment still reaches a usable filesystem.
            qmp("device_add",driver="usb-storage",bus="eh.0",port="1",drive="disk",id="brief")
            time.sleep(.03)
            qmp("device_del",id="brief")
            time.sleep(.15)
            qmp("device_add",driver="usb-storage",bus="eh.0",port="1",drive="disk",id="last")
            wait("USB storage mounted",6)
            vm.stdin.write(b"\x14")
            vm.stdin.flush()
            wait("EHCI interrupt received")
            print("PASS EHCI hot plug, five detachments, interrupted debounce and final remount")
        finally:
            vm.terminate()
            vm.wait(timeout=6)
