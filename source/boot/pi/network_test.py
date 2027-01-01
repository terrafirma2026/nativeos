"""Private Pi 4 VM with disposable Ed25519 keys and a disposable SD card."""
import json, os, shutil, socket, subprocess, tempfile, time
from pathlib import Path
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PrivateFormat, PublicFormat, NoEncryption
from pi4 import guest

def test(tmp):
    card=tmp/"sd.img"
    shutil.copyfile(Path(os.getenv("BUILD_DIR","build"))/"pi/NativeOS-Pi4.img",card)
    cmd=guest(card,tmp,False)
    host,user=Ed25519PrivateKey.generate(),Ed25519PrivateKey.generate()
    key=tmp/"client"
    key.touch(mode=0o600)
    key.write_bytes(user.private_bytes(Encoding.PEM,PrivateFormat.OpenSSH,NoEncryption()))
    # Reserve a property with a random marker. No key material in argv.
    marker=os.urandom(64)
    dt=tmp/"qemu.dtb"
    subprocess.run(["fdtput","-t","bx",dt,"/chosen","native,console-keys",
                    *("%02x"%b for b in marker)],check=True)
    blob=dt.read_bytes()
    assert blob.count(marker)==1
    dt.write_bytes(blob.replace(marker,host.private_bytes_raw()+user.public_key().public_bytes_raw()))
    with socket.socket() as probe:
        probe.bind(("127.0.0.1",0))
        port=probe.getsockname()[1]
    known=tmp/"known"
    known.write_bytes(f"[127.0.0.1]:{port} ".encode()+host.public_key().public_bytes(
        Encoding.OpenSSH, PublicFormat.OpenSSH)+b"\n")
    opts=["-F","/dev/null","-i",key,"-o","IdentitiesOnly=yes","-o","BatchMode=yes",
          "-o","StrictHostKeyChecking=yes","-o",f"UserKnownHostsFile={known}",
          "-o","GlobalKnownHostsFile=/dev/null","-o","LogLevel=ERROR","-o",f"Port={port}"]
    def ssh(command):
        return subprocess.check_output(["ssh",*opts,"lab@127.0.0.1",command],timeout=25).decode()
    log=tmp/"uart.log"
    cmd+=["-drive",f"if=sd,format=raw,file={card}","-display","none","-serial",f"file:{log}",
          "-nic",f"user,id=lan,restrict=on,hostfwd=tcp:127.0.0.1:{port}-:2222","-qmp","stdio"]
    with subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True) as vm:
        def wait_for(text,n=1):
            for _ in range(300):
                if log.exists() and log.read_text().count(text)>=n:return
                if vm.poll() is not None:break
                time.sleep(.05)
            raise AssertionError(text)
        def q(command,**args):
            print(json.dumps(dict(execute=command,arguments=args)),file=vm.stdin,flush=True)
            for line in vm.stdout:
                reply=json.loads(line)
                if "error" in reply:raise RuntimeError(reply)
                if "return" in reply:return
            raise RuntimeError("VM stopped")
        try:
            assert "QMP" in json.loads(vm.stdout.readline())
            q("qmp_capabilities")
            wait_for("SD workspace ready")
            wait_for("Desktop ready")
            wait_for("SSH listening")
            assert "Raspberry Pi 4" in ssh("status")
            assert "GENET" in ssh("net")
            assert int(ssh("gpu").split()[-1])>0
            print("PASS key-only SSH, framebuffer DMA and GENET report")
            report=ssh("cores")
            print(report)
            assert report.count(" idle")==3
            assert ssh("core 0 status").strip()=="Core 0 foreground"
            for cmd in ("core 0 stop","core 4 start","core 2 stop extra"):
                try:
                    ssh(cmd)
                except subprocess.CalledProcessError as e:
                    assert e.returncode==2
                else:
                    raise AssertionError(cmd)
            print("PASS foreground status and invalid worker command rejection")
            x=1
            for _ in range(1024):
                x^=(x<<13)&0xffffffff
                x^=x>>17
                x^=(x<<5)&0xffffffff
            for i in (1,2,3):
                ssh(f"core {i} benchmark")
            report=ssh("cores")
            print(report)
            assert report.count(f"idle samples 1024 value {x}")==3
            ssh("core 2 start xorshift")
            assert "running" in ssh("core 2 status")
            ssh("core 2 stop")
            assert "idle" in ssh("core 2 status")
            ssh("core 2 start fir")
            assert "running" in ssh("core 2 status")
            ssh("core 2 stop")
            assert "idle" in ssh("core 2 status")
            print("PASS three targeted worker wakes, 1024-sample results, FIR start and stop")
            payload=os.urandom(70031)
            (tmp/"input").write_bytes(payload)
            subprocess.run(["sftp",*opts,"-b","-","lab@127.0.0.1"],cwd=tmp,
                input=b"put input /workspace/roundtrip.bin\nget /workspace/roundtrip.bin output\nrm /workspace/roundtrip.bin\n",
                check=True,timeout=45)
            assert (tmp/"output").read_bytes()==payload
            print("PASS SSH and SFTP through emulated GENET and the SD workspace")
            q("set_link",name="lan",up=False)
            wait_for("Ethernet link down")
            q("set_link",name="lan",up=True)
            wait_for("IPv4 transport ready",2)
            assert "GICv2" in ssh("irq")
            print("PASS SSH reconnect after link loss")
        except Exception:
            if log.exists():print(log.read_text())
            raise
        finally:
            vm.terminate()
            vm.wait(timeout=5)

with tempfile.TemporaryDirectory() as tmp:
    test(Path(tmp))
