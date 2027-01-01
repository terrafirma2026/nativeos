"""Boot the packaged ARM installer on QEMU virt. Only temporary disk files are writable."""
from pathlib import Path
import os, re, shutil, struct, subprocess, sys, tempfile, time
from virt_usb import add_host
from virt_display import connect, screens

choices={"--sd":("sd","microSD"),"--emmc":("emmc","eMMC"),"--nvme":("nvme","NVMe")}
flag=next((k for k in choices if k in sys.argv),None)
if flag:sys.argv.remove(flag)
transport,label=choices.get(flag,("usb","USB"))
nvme=transport=="nvme"
card=transport in ("sd","emmc")
capacity=4096 if card else 256
if card:
    slot,model=(4,"sd-card") if transport=="sd" else (3,"emmc")
    endpoint=["-device",f"sdhci-pci,addr={slot}","-device",f"{model},drive=disk"]
else:
    endpoint=["-device","nvme,drive=disk,serial=NativeSSD,addr=2" if nvme else "usb-storage,bus=x.0,drive=disk"]
whole="--all" in sys.argv
if whole:sys.argv.remove("--all")
size=capacity-65 if whole else 160
iso=Path(sys.argv[1]).resolve()
with iso.open("rb") as f:
    mbr=f.read(512)
esp=f"{iso}@@{struct.unpack_from('<I',mbr,470)[0]*512}"
def wait(text,seconds=55):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        if text in log.read_text(errors="replace"):
            return
        if vm.poll() is not None:
            break
        time.sleep(.1)
    raise AssertionError(text+" missing:\n"+log.read_text(errors="replace")[-1400:])

with tempfile.TemporaryDirectory() as folder:
    tmp=Path(folder)
    log=tmp/"console"
    for file in ("opi5plus/install.img","host.cpio"):
        subprocess.run(["mcopy","-i",esp,"::/"+file,tmp],check=True)
    # The source appears as a writable USB drive large enough for installation.
    # Only the separate target may appear in the list.
    source=tmp/"source.img"
    shutil.copyfile(iso,source)
    with source.open("r+b") as f:f.truncate(512<<20)
    target=tmp/"target.img"
    with target.open("xb") as f:
        f.truncate(capacity<<20)
    cmd=["qemu-system-aarch64","-M","virt,gic-version=3","-cpu","cortex-a76","-m","1G","-smp","4",
         "-display","none","-serial","stdio","-monitor","none","-nic","none","-no-reboot",
         "-kernel",tmp/"install.img","-initrd",tmp/"host.cpio",
         "-append","quiet console=ttyAMA0,115200 native_mode=install native_fw=OPI5PLUS native_serial",
         "-device","qemu-xhci,addr=1,id=x","-drive",f"if=none,file={target},format=raw,id=disk",
         *endpoint,
         "-drive",f"if=none,file={source},format=raw,id=live",
         "-device","usb-storage,bus=x.0,drive=live"]
    if nvme:
        spare=tmp/"spare.img"
        with spare.open("xb") as f:f.truncate(384<<20)
        cmd+=["-drive",f"if=none,file={spare},format=raw,id=spare","-device","usb-storage,bus=x.0,drive=spare"]
    with log.open("wb") as out,subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=out) as vm:
        try:
            for prompt,keys in [("Install to drive","d"),("Attached drives","1"),
                                ("[f] Erase drive","f"),("Size in MiB","a" if whole else "160\r"),("Type ERASE","erase")]:
                wait(prompt)
                if prompt=="Attached drives":
                    rows=log.read_text(errors="replace").split(prompt)[0]
                    assert f"{capacity} MiB" in rows and "512 MiB" not in rows,rows[-800:]
                    if nvme:
                        assert "384 MiB" in rows and rows.index("256 MiB")<rows.index("384 MiB"),rows[-800:]
                vm.stdin.write(keys.encode())
                vm.stdin.flush()
            wait("Orange Pi 5 Plus installation complete")
            wait("Press r to restart")
        finally:
            vm.terminate()
            vm.wait(timeout=8)
    if nvme:
        with spare.open("rb") as f:assert not any(f.read(512))
    with target.open("rb") as f:
        b=f.read(512)
    ident=b[400:416].decode()
    assert re.fullmatch("[0-9a-f]{16}",ident)
    assert struct.unpack_from("<II",b,470)==(65*2048,size*2048)
    system=f"{target}@@{1<<20}"
    data=f"{target}@@{65<<20}"
    env=subprocess.check_output(["mtype","-i",system,"::opi5plus/workspace.env"])
    assert env.strip()==f"bootargs=native.workspace={transport}-{ident}".encode()
    for path in ("boot.scr","opi5plus/native.img"):
        subprocess.run(["mdir","-i",system,"::"+path],check=True,stdout=subprocess.DEVNULL)
    subprocess.run(["mdir","-i",data,"::workspace"],check=True,stdout=subprocess.DEVNULL)
    print(f"PASS Orange Pi {transport} installer, Live media excluded, {size} MiB workspace")

    if transport=="usb":
        subprocess.run([sys.executable,"-B",Path(__file__).parents[1]/"raspberry-pi-4/menu_test.py",
                        iso,"arm-handoff",target],check=True)
    if len(sys.argv)>2:
        # Only the load address, UART and emulated buses differ on Arm virt.
        image=Path(sys.argv[2]).resolve()
        dt=tmp/"virt.dtb"
        subprocess.run(["qemu-system-aarch64","-M","virt,gic-version=3,highmem=off,dumpdtb="+str(dt),
                        "-cpu","cortex-a76","-m","256M","-smp","8","-display","none","-nic","none"],check=True)
        add_host(dt,1)
        if transport=="usb":
            add_host(dt,2)
        native=["qemu-system-aarch64","-M","virt,gic-version=3,highmem=off","-cpu","cortex-a76",
                "-m","256M","-smp","8","-display","none","-serial","stdio","-monitor","none","-nic","none",
                "-kernel",image,"-dtb",dt,"-append",env.decode().strip().split("=",1)[1],
                "-device","qemu-xhci,addr=1,id=x","-drive",f"if=none,file={target},format=raw,id=disk"]
        # Optional virt firmware exercises installed drive lookup and boot.scr.
        # Substitute only the virt image, keeping the installed selection file.
        firmware=os.getenv("NATIVE_ARM_VIRT_UBOOT")
        if firmware and (nvme or card):
            subprocess.run(["mcopy","-oi",system,image,"::opi5plus/native.img"],check=True)
            kernel=native.index("-kernel")
            native[kernel:kernel+6]=["-bios",firmware]
        read_file=["mtype","-i",data,"::workspace/Documents/Untitled.txt"]
        if (nvme or card) and not firmware:
            boot=native.index("-append")+1
            tagged=native[boot]
            bad=tagged[:-1]+("0" if tagged[-1]!="0" else "1")
            for which in ("native.workspace=ram",bad):
                trial=native+endpoint
                trial[boot]=which
                with log.open("wb") as out,subprocess.Popen(trial,stdin=subprocess.DEVNULL,stdout=out) as vm:
                    try:
                        wait("Desktop ready",24)
                        state=log.read_text()
                        assert label+" controller detected" in state and "RAM workspace ready" in state
                        assert (label+" workspace unavailable" in state)==(which==bad)
                        assert label+" workspace ready" not in state
                    finally:
                        vm.terminate()
                        vm.wait(timeout=8)
            print(f"PASS Live discovers {label} without claiming it, unrelated workspace rejected")
        layout=nvme and not firmware
        if layout:
            screens(dt,True,True)
            native+=["-device","usb-kbd,bus=x.0","-qmp",f"unix:{tmp}/qmp,server=on,wait=off"]
        trace=tmp/"sdhci.log"
        if card:native+=["-trace",f"enable=sdhci_adma*,file={trace}"]
        for run in (("ehci","moved","xhci") if transport=="usb" else ("write","read")):
            first=run in ("ehci","write")
            boot=native

            devices=endpoint
            if run=="ehci":
                # No other controller can satisfy the mount, writes or flush.
                boot=native.copy()
                boot[boot.index("qemu-xhci,addr=1,id=x")]="usb-ehci,addr=5,id=eh"
                devices=["-device","usb-storage,bus=eh.0,port=1,drive=disk"]
            if run=="moved":
                # Move the target to the other controller and leave unrelated media on the first.
                devices=["-device","qemu-xhci,addr=2,id=y",
                            "-drive",f"if=none,file={source},format=raw,id=other,readonly=on",
                            "-device","usb-storage,bus=x.0,drive=other",
                            "-device","usb-storage,bus=y.0,drive=disk"]
            with log.open("wb") as out,subprocess.Popen(boot+devices,stdin=subprocess.PIPE,stdout=out) as vm:
                try:
                    wait("Desktop ready",24)
                    if card:assert "SDHCI ADMA2 ready" in log.read_text()
                    if firmware and (nvme or card):
                        assert "Starting kernel" in log.read_text()
                    assert label+" workspace ready" in log.read_text(),log.read_text()
                    if run=="ehci":
                        assert "EHCI disk ready" in log.read_text()
                        vm.stdin.write(b"\x14")
                        vm.stdin.flush()
                        wait("EHCI interrupt received",6)
                    if nvme:
                        vm.stdin.write(b"\x14")
                        vm.stdin.flush()
                        wait("NVMe interrupt received",6)
                    if layout:
                        wait("USB keyboard ready",8)
                        control,qmp=connect(tmp)
                        with control:
                            if first:
                                for key in ("f5","down","minus","right","m","esc"):
                                    qmp("send-key",keys=[{"type":"qcode","data":key}])
                                    time.sleep(.55)
                                time.sleep(.6)
                            # Compare the launcher on output 2 across a reboot.
                            qmp("pmemsave",val=0x49000000+3264*576,size=3264*24,filename=str(tmp/"bar"))
                            pixels=(tmp/"bar").read_bytes()
                            launcher=b"".join(pixels[j:j+400] for j in range(0,len(pixels),3264))
                            if first:
                                assert launcher.count(bytes.fromhex("50313900"))>500
                                bar=launcher
                            else:
                                assert bar==launcher
                                print("PASS installed ARM dual displays restore primary and scale after reboot")
                    if first:
                        for keys in (b"\x07",b"hello",b"\x13",b"\r"):
                            vm.stdin.write(keys)
                            vm.stdin.flush()
                            time.sleep(.6)
                        # Let the async save actually reach the backing file before
                        # simulating power loss, even when several VMs share a host.
                        end=time.monotonic()+20
                        while time.monotonic()<end:
                            saved=subprocess.run(read_file,capture_output=True)
                            if saved.returncode==0 and saved.stdout==b"hello":break
                            time.sleep(.2)
                        else:
                            raise AssertionError((log.read_text(),saved.stderr,saved.stdout))
                finally:
                    vm.terminate()
                    vm.wait(timeout=8)
            if card:
                events=trace.read_text()
                assert "sdhci_adma_loop" in events and "sdhci_adma_transfer_completed" in events
        assert subprocess.check_output(read_file)==b"hello"
        if transport=="usb":print("PASS EHCI interrupt, USB workspace write and remount on both xHCI hosts")
        elif firmware:print(f"PASS U-Boot {label} startup")
        if nvme:print("PASS NVMe IRQ")
        print("PASS NativeOS saved from Notepad and remounted the installed disk after restart")
