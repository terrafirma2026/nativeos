"""Exercise the actual Pi menu on disposable drives. Requires QEMU raspi4b with PCIe."""
import json, os, shutil, struct, subprocess, sys, tempfile, time
from pathlib import Path

iso=Path(sys.argv[1]).resolve()
mode=sys.argv[2]
installed=Path(sys.argv[3]).resolve() if mode=="arm-handoff" and len(sys.argv)>3 else None
sd_target=mode=="install-sd"
install=sd_target or mode=="install"
out=Path(os.getenv("BUILD_DIR","build")).resolve()/"pi"
out.mkdir(parents=True,exist_ok=True)

with tempfile.TemporaryDirectory() as tmp:
    td=Path(tmp)
    log=td/"uart.log"
    with iso.open("rb") as f:
        mbr=f.read(512)
    assert mbr[466]==0xef
    boot=f"{iso}@@{struct.unpack_from('<I',mbr,470)[0]*512}"
    dt=td/"qemu.dtb"
    for name,path in (("menu.bin",td/"menu.bin"),("bcm2711-rpi-4-b.dtb",dt)):
        subprocess.run(["mcopy","-i",boot,"::"+name,path],check=True)
    # Emulate firmware serial routing and the legacy SD wiring of raspi4b.
    for node,prop,value in (("/aliases","mmc0","/soc/mmc@7e300000"),
            ("/soc/mmc@7e300000","status","okay"),("/soc/mmcnr@7e300000","status","disabled"),
            ("/emmc2bus/mmc@7e340000","status","disabled"),
            ("/soc/mmc@7e300000","compatible","brcm,bcm2835-sdhci"),
            ("/aliases","serial0","/soc/serial@7e201000"),("/aliases","serial1","/soc/serial@7e215040"),
            ("/soc/serial@7e201000/bluetooth","status","disabled"),("/soc/rng@7e104000","status","disabled")):
        subprocess.run(["fdtput","-t","s",dt,node,prop,value],check=True)
    sd=td/"live.img"
    shutil.copyfile(iso,sd)
    if mode in ("arm-handoff","arm-installer"):
        # Reuse Pi U-Boot to exercise the shipped RK3588 script. The VM has
        # GICv2, so the other board's image must park before any GICv3 access.
        tools=Path(os.environ.get("PI_TOOLS",Path.home()/".cache/nativeos/pi-tools"))
        harness=td/"probe.cmd"
        source="usb 0 1" if installed else "${bus} ${unit} 2"
        harness.write_text("".join(f"setenv {k} {v}\n" for k,v in zip(
            ("devtype","devnum","distro_bootpart"),source.split()))+"""
setenv kernel_addr_r 0x02000000
setenv fdtfile wrong.dtb
load ${devtype} ${devnum}:${distro_bootpart} 0x00c00000 boot.scr
source 0x00c00000
echo Unrelated board skipped
setenv native_mode
setenv fdtfile rockchip/rk3588-orangepi-5-plus.dtb
source 0x00c00000
echo BOOT FAILURE
""")
        subprocess.run([tools/"ubsrc/tools/mkimage","-A","arm64","-T","script","-C","none",
                        "-n","Probe","-d",harness,td/"probe.scr"],check=True,stdout=subprocess.DEVNULL)
        copy=f"{sd}@@{struct.unpack_from('<I',mbr,470)[0]*512}"
        subprocess.run(["mcopy","-oi",copy,td/"probe.scr","::native.scr"],check=True)
    with sd.open("r+b") as f:f.truncate(1<<(iso.stat().st_size-1).bit_length())
    usb=td/"target.img"
    with usb.open("xb") as f:f.truncate(256<<20)
    if sd_target:sd,usb=usb,sd
    cmd=["qemu-system-aarch64","-M","raspi4b","-kernel",td/"menu.bin","-dtb",dt,
         "-drive",f"file={sd},if=sd,format=raw","-device","qemu-xhci,id=x,bus=pcie.1,msi=off,msix=off",
         "-device","usb-kbd,bus=x.0","-display","none","-nic","none","-qmp","stdio","-serial","file:"+str(log),"-no-reboot"]
    if installed:
        assert installed.is_file()
        cmd+=["-drive",f"file={installed},if=none,format=raw,id=target,snapshot=on",
              "-device","usb-storage,bus=x.0,drive=target"]
    if install:
        cmd+=["-drive",f"file={usb},if=none,format=raw,id=target","-device","usb-storage,bus=x.0,drive=target"]
    with subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True) as vm:
        def q(op,**args):
            print(json.dumps(dict(execute=op,arguments=args)),file=vm.stdin,flush=True)
            for line in vm.stdout:
                event=json.loads(line)
                if "error" in event: raise RuntimeError(event)
                if "return" in event:return
            raise RuntimeError("VM exited")
        def wait(text,seconds):
            end=time.monotonic()+seconds
            while time.monotonic()<end and vm.poll() is None:
                if text in log.read_text(errors="replace"):return
                time.sleep(.1)
            raise RuntimeError(text+" missing, "+log.read_text(errors="replace")[-340:])
        def keys(*seq):
            for key in seq:
                q("human-monitor-command",**{"command-line":"sendkey "+key+" 60"})
                time.sleep(.28)
        def screen():
            q("screendump",filename=str(out/(mode+"-menu.png")),format="png")
        try:
            assert "QMP" in json.loads(vm.stdout.readline())
            q("qmp_capabilities")
            if mode in ("arm-handoff","arm-installer"):
                wait("Unrelated board skipped",35)
                if not installed:
                    wait("Install to drive",10)
                    if mode=="arm-installer":keys("down","ret")
                    else:keys("ret")
                wait("Starting kernel",110 if mode=="arm-installer" else 30)
                if mode=="arm-installer":
                    print("PASS Orange Pi menu and Rockchip installer handoff")
                    sys.exit(0)
                time.sleep(1)
                text=log.read_text(errors="replace")
                assert vm.poll() is None and "Abort" not in text and "BOOT FAILURE" not in text,text[-700:]
                if installed:
                    import re
                    address=re.findall(r"Working FDT set to (?:0x)?([0-9a-fA-F]+)",text)[-1]
                    q("pmemsave",val=int(address,16),size=128*1024,filename=str(dt))
                    args=subprocess.check_output(["fdtget","-t","s",dt,"/chosen","bootargs"])
                    with installed.open("rb") as disk:
                        disk.seek(400)
                        key=disk.read(16)
                        assert any(b"native.workspace="+bus+b"-"+key in args for bus in (b"usb",b"nvme")),args
                    print("PASS installed boot.scr selects its paired workspace through U-Boot")
                else:
                    print("PASS U-Boot filter, ISO load, booti and GICv2 rejection")
                sys.exit(0)
            wait("3. Install",35)
            print("PASS Pi menu",flush=True)
            if mode!="live":keys(*(["down"]*(2 if install else 1)),"ret")
            wait("Starting kernel",260)
            if install:
                wait("Install and maintenance",110)
                keys("d")
                wait("Attached drives",25)
                targets=log.read_text(errors="replace").split("Attached drives")[0]
                assert ("mmcblk" if sd_target else "/dev/sda") in targets
                assert targets.count(" MiB   ")==1,targets
                keys("1")
                wait("[f] Erase drive",15)
                keys("f")
                wait("Size in MiB",15)
                if sd_target:keys("1","6","0","ret")
                else:keys("a")
                wait("Type ERASE",15)
                keys(*"erase")
                wait("Pi installation complete",150)
            else:
                if mode=="debug":wait("NativeOS Debug guest",120)
                wait("Desktop ready",190)
                if mode=="live":wait("USB keyboard ready",15)
            print("PASS Pi "+mode,flush=True)
        finally:
            if vm.poll() is None:
                try:screen()
                finally:vm.terminate()
            shutil.copyfile(log,out/(mode+".log"))
    if install:
        target=["--sd",sd] if sd_target else ["--usb",usb]
        with target[1].open("rb") as f:
            start,count=struct.unpack_from("<II",f.read(512),470)
            assert start==65*2048 and count==(160 if sd_target else 191)*2048
            f.seek(start*512+32)
            assert int.from_bytes(f.read(4),"little")==count
            print("PASS Pi workspace",count//2048,"MiB")
        # QEMU loads the kernel directly. Also check the firmware's boot selection.
        system=f"{target[1]}@@{1<<20}"
        config=subprocess.check_output(["mtype","-i",system,"::config.txt"]).splitlines()
        assert b"kernel=kernel8.img" in config and b"kernel=menu.bin" not in config
        for overlay in ("disable-bt","dwc2,dr_mode=peripheral"):
            assert f"dtoverlay={overlay}".encode() in config
            name=overlay.split(",")[0]
            subprocess.run(["mdir","-i",system,f"::overlays/{name}.dtbo"],stdout=subprocess.DEVNULL,check=True)
        print("PASS installed boot configuration and overlay")
        subprocess.run([sys.executable,"-Bu","boards/raspberry-pi-4/check.py",*target],check=True)
