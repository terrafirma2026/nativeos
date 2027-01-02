"""Isolated QEMU USB bus. Only translates usbredir transactions into S3 bus tokens."""
import json
import os
import select
import socket
import struct
import subprocess
import time
from contextlib import ExitStack
from pathlib import Path

env = os.environ
direct = env.get("UNPLUG") == "direct"
pack = struct.pack
unpack = struct.unpack


def spawn(args, name, *fds):
    log = stack.enter_context(open(name + ".log", "wb"))
    proc = subprocess.Popen(args, stdout=log, stderr=log, pass_fds=[s.fileno() for s in fds])
    def finish():
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        elif proc.returncode:
            print(name, Path(name + ".log").read_text()[-800:])
    stack.callback(finish)
    for fd in fds:
        fd.close()
    return proc


def pair():
    a, b = socket.socketpair()
    a.settimeout(3)
    return stack.enter_context(a), stack.enter_context(b)


def chardev(name, sock):
    return ["-chardev", f"socket,id={name},fd={sock.fileno()}"]


class Port:
    def __init__(self, role, uart):
        self.role = role
        self.name = "controller" if role else "receiver"
        self.debug = Path(self.name + ".txt")
        self.debug.write_bytes(b"")
        phy, end = pair()
        self.phy = stack.enter_context(phy.makefile("rwb", buffering=0))
        self.s3 = spawn([env["S3_QEMU"], "-M", "esp32s3", "-display", "none", "-nodefaults",
                         "-kernel", f"s3-{role}.elf", *chardev("phy", end),
                         "-global", "esp32s3-usb.chardev=phy", *chardev("wire", uart),
                         "-serial", "chardev:wire"], f"s3-{role}", end, uart)
        host, pc = pair()
        extra, fds = [], []
        if role:
            source, peer = pair()
            self.source = Loopback(source)
            extra = [*chardev("source", peer), "-device", "usb-redir,chardev=source,bus=x.0,port=2"]
            fds.append(peer)
        self.pc = spawn(["qemu-system-x86_64", "-L", env["QEMU_DATA"], "-machine", "q35",
                         "-cpu", "max", "-smp", "4,cores=4,threads=1,sockets=1",
                         "-accel", "tcg", "-m", "384", "-nic", "none", "-display", "none",
                         "-no-reboot", "-snapshot", "-monitor", "none", "-serial", "none",
                         "-debugcon", "file:" + str(self.debug),
                         "-drive", "if=pflash,unit=0,format=raw,readonly=on,file=" + env["OVMF_CODE"],
                         "-drive", "if=pflash,unit=1,format=raw,file=" + env["OVMF_VARS"],
                         "-drive", "if=none,id=disk,format=raw,file=hd.img",
                         "-device", "nvme,drive=disk,serial=TestOnly,addr=7,bootindex=1",
                         "-device", f"qemu-xhci,id=x,addr={6-role}",
                         *chardev("port", pc), "-device", "usb-redir,chardev=port,bus=x.0,port=1", *extra],
                        self.name, pc, *fds)
        self.init_bus(host)

    def init_bus(self, host):
        self.host = host
        self.send(0, 0, pack("<64sI", b"NativeOS simulated USB bus", 0x72))
        self.ready = self.attached = False
        self.incoming = {}
        self.outgoing = {}
        self.periodic = set()
        self.config = 0
        self.motion = []
        self.bulk = []
        self.pending_control = None
        self.controls = 0
        self.discovery = []
        self.descriptors = set()

    def token(self, line):
        self.phy.write((line + "\n").encode())
        return json.loads(self.phy.readline())

    def transfer(self, line):
        end = time.monotonic() + 2
        while time.monotonic() < end:
            answer = self.token(line)
            if answer["result"] != "NAK":
                if answer["result"] not in ("DATA", "ACK"):
                    raise RuntimeError((line, answer))
                return bytes.fromhex(answer["data"])
            time.sleep(.001)
        raise TimeoutError((self.name, line, answer))

    def control(self, typ, req, value, index, length):
        setup = pack("<BBHHH", typ, req, value, index, length)
        self.transfer("setup 0 " + setup.hex())
        data = self.transfer("in 0")
        if typ & 128:
            self.transfer("out 0")
        return data

    def send(self, kind, tag, body=b""):
        self.host.sendall(pack("<IIQ" if kind else "<III", kind, len(body), tag) + body)

    def attach(self):
        if self.token("state")["dctl"] & 2:
            return
        if not self.discovery and not self.pending_control:
            self.token("reset")
            self.token("enum")
        if direct and self.name == "receiver":
            # usbredir needs endpoint metadata before it announces a device.
            # Keep servicing the other bus while EP0 waits on the source.
            if self.pending_control:
                self.service()
                return
            if len(self.discovery)<2:
                value, length = [(256,18),(512,64)][len(self.discovery)]
                self.pending_control = None, pack("<BBBBHHH",128,6,128,0,value,0,length)
                self.transfer("setup 0 "+pack("<BBHHH",128,6,value,0,length).hex())
                return
            dev,cfg = self.discovery
        else:
            dev = self.control(128, 6, 256, 0, 18)
            cfg = self.control(128, 6, 512, 0, 64)
        assert len(dev) == 18 and len(cfg) == cfg[2] and dev[8:10] == b"\xfe\xca"
        classes = [bytearray(32) for _ in range(4)]
        types = bytearray([255]*32)
        intervals, interfaces, sizes = bytearray(32), bytearray(32), [0]*32
        for i in (0, 16):
            types[i], sizes[i] = 0, 64
        off = 9
        while off < len(cfg):
            block = cfg[off:off+cfg[off]]
            assert len(block) >= 2
            if block[1] == 4:
                iface = block[2]
                for field, pos in zip(classes, (2, 5, 6, 7)):
                    field[iface] = block[pos]
            if block[1] == 5:
                i = (block[2] & 15) + (16 if block[2] & 128 else 0)
                types[i], intervals[i], interfaces[i], sizes[i] = block[3], block[6], iface, block[4]
            off += len(block)
        self.send(4, 0, pack("<I", cfg[4]) + b"".join(classes))
        self.send(5, 0, types + intervals + interfaces + pack("<32H", *sizes))
        self.send(1, 0, bytes([1]) + dev[4:7] + dev[8:14])
        self.attached = True
        print(self.name, "enumerated", "%04x:%04x" % unpack("<HH",dev[8:12]), cfg[4], "interfaces")

    def recv(self, size):
        buf = bytearray()
        while len(buf) < size:
            part = self.host.recv(size-len(buf))
            if not part:
                raise EOFError(self.name)
            buf += part
        return bytes(buf)

    def process(self):
        kind, size, tag = unpack("<IIQ", self.recv(16)) if self.ready else unpack("<III", self.recv(12))
        assert size <= 65536
        body = self.recv(size)
        if kind == 0:
            self.ready = True
        elif kind == 3:
            self.token("reset")
            self.token("enum")
            self.config = 0
        elif kind in (6, 7):
            if kind == 6:
                self.config = body[0]
                self.control(0, 9, self.config, 0, 0)
            self.send(8, tag, bytes([0, self.config]))
        elif kind == 100:
            ep, req, typ, _, value, index, n = unpack("<BBBBHHH", body[:10])
            live = (direct and (typ,req)==(128,6) and value in (256,512) and
                    (self.name=="receiver" or (self.name=="source" and self.peer.pending_control)))
            if live or (typ, req) in ((0x41,0x51),(0xc1,0x52)) or (typ,req,value)==(0x81,6,0x2400):
                assert self.pending_control is None
                self.pending_control = (tag, body)
                if isinstance(self, Loopback):
                    if typ==0x81:
                        self.descriptor=bytes([14,36])+os.urandom(12)
                    if typ==0x41:
                        self.saved=body[10:]
                    data = self.control(typ,req,value,index,n) if live else {
                        0x81:self.descriptor,0x41:b"",0xc1:self.saved[::-1]}[typ]
                    self.finish_control(data)
                else:
                    self.transfer("setup 0 "+pack("<BBHHH",typ,req,value,index,n).hex())
                    if not typ&128 and n:
                        self.transfer("out 0 "+body[10:].hex())
            else:
                data = self.control(typ, req, value, index, n)
                self.send(100, tag, body[:8]+pack("<H", len(data))+data)
        elif kind == 101:
            ep, _, n, stream, high = unpack("<BBHIH", body[:10])
            assert high == 0
            if ep & 128:
                self.incoming[tag] = (ep, n, bytearray())
            else:
                data = body[10:]
                assert len(data) == n
                self.outgoing[tag] = (ep, body, 0)
        elif kind in (15, 16):
            ep = body[0]
            (self.periodic.add if kind == 15 else self.periodic.discard)(ep)
            self.send(17, tag, bytes([0, ep]))
        elif kind == 21:
            self.incoming.pop(tag, None)
            self.outgoing.pop(tag, None)
        else:
            raise ValueError((self.name, kind, tag, body.hex()))

    def finish_control(self, data):
        tag, body = self.pending_control
        self.pending_control = None
        if isinstance(self, Loopback):
            assert self.expected is None
            self.expected = body, data
        else:
            assert self.peer.expected == (body, data), (self.peer.expected, body, data)
            self.peer.expected = None
        self.controls += 1
        if tag is None:
            self.discovery.append(data)
            return
        if body[2]==128 and body[1]==6:
            self.descriptors.add(body[5])
        n = len(data) if body[2]&128 else len(body)-10
        self.send(100, tag, body[:8]+pack("<H",n)+data)

    def service(self):
        if self.pending_control:
            answer = self.token("in 0")
            if answer["result"]!="NAK":
                assert answer["result"]=="DATA", answer
                if self.pending_control[1][2]&128:
                    self.transfer("out 0")
                self.finish_control(bytes.fromhex(answer["data"]))
        # A NAK on one port must leave the opposite port free to post
        # the matching read. Keep OUTs ordered across packet boundaries.
        if self.outgoing:
            tag = next(iter(self.outgoing))
            ep, body, offset = self.outgoing[tag]
            data = body[10:]
            chunk = data[offset:offset+64]
            answer = self.token(f"out {ep} " + chunk.hex())
            if answer["result"] != "NAK":
                assert answer["result"] == "ACK", answer
                offset += len(chunk)
                if offset == len(data):
                    self.bulk.append((ep, data.hex()))
                    self.send(101, tag, body[:10])
                    del self.outgoing[tag]
                else:
                    self.outgoing[tag] = (ep, body, offset)
        for tag, (ep, capacity, buf) in list(self.incoming.items()):
            answer = self.token(f"in {ep&15}")
            if answer["result"] == "NAK":
                continue
            assert answer["result"] == "DATA", answer
            chunk = bytes.fromhex(answer["data"])
            buf.extend(chunk)
            assert len(buf) <= capacity
            if len(chunk) < 64 or len(buf) == capacity:
                self.bulk.append((ep, buf.hex()))
                self.send(101, tag, pack("<BBHIH", ep, 0, len(buf), 0, 0) + buf)
                del self.incoming[tag]
        for ep in self.periodic:
            answer = self.token(f"in {ep&15}")
            if answer["result"] == "DATA":
                data = bytes.fromhex(answer["data"])
                self.motion.append(data.hex())
                self.send(103, 0, pack("<BBH", ep, 0, len(data))+data)


class Loopback(Port):
    """Independent vendor device on xHCI port 2. No direct link to either S3."""
    def __init__(self, host):
        self.name = "source"
        self.init_bus(host)
        self.replies = []
        self.expected = None
        self.descriptor = b""
        self.saved = b""
        self.ep = 1 if direct else 3

    def control(self, typ, req, value, index, length):
        if req == 9:
            return b""
        assert req == 6, (typ, req, value)
        desc = {256: bytes([18,1,0,2,0,0,0,64,0xfe,0xca,3,0xee,0,1,0,0,0,1]),
                512: bytes([9,2,39,0,1,1,0,128,50, 9,4,0,0,3,255,0,0,0,
                            7,5,self.ep,2,64,0,0, 7,5,128+self.ep,2,64,0,0, 7,5,129+self.ep,3,3,0,1])}
        return desc[value][:length]

    def token(self, line):
        if line == "state":
            return {"dctl": 0}
        if line in ("reset", "enum"):
            self.replies.clear()
            return
        if line.startswith(f"out {self.ep} "):
            self.replies.append(line[6:])
            return {"result":"ACK"}
        if line == f"in {self.ep}" and self.replies:
            return {"result":"DATA", "data":self.replies.pop(0)}
        if line == f"in {self.ep+1}" and len(self.bulk)==6 and not self.motion:
            return {"result":"DATA", "data":"0003fe"}
        assert line in (f"in {self.ep}", f"in {self.ep+1}"), line
        return {"result":"NAK"}


def test():
    left, right = pair()
    a, b = Port(1, left), Port(0, right)
    ports = (a, b, a.source)
    b.peer = a.source
    a.source.peer = b
    unplug = env.get("UNPLUG", "controller")
    finish = {"controller": "controller unplug + stale pipe rejection",
              "source": "source unplug + peripheral disconnected + ISO interval"}["controller" if direct else unplug]
    iso = 0
    interval = os.urandom(37)
    end = time.monotonic()+55
    disconnected = False
    while time.monotonic()<end:
        ready = select.select([p.host for p in ports], [], [], .003)[0]
        for port in ports:
            if port is not a.source and (port.pc.poll() is not None or port.s3.poll() is not None):
                raise RuntimeError(port.name+" guest exited")
            if port.host in ready:
                port.process()
            if port.attached and not (disconnected and port is b):
                port.service()
        logs = [p.debug.read_text() for p in (a,b)]
        if any("FAIL" in s for s in logs):
            raise RuntimeError(logs)
        if all("boot\n" in s for s in logs):
            for port in ports:
                if port.ready and not port.attached and not disconnected:
                    port.attach()
        if "PASS RECEIVER" in logs[1] and "report completed" in logs[0] and not disconnected:
            (a.source if unplug == "source" else a).send(2, 0)
            disconnected = True
        # The receiver VM has halted. Drive the S3 token model directly for
        # one synthetic service interval, keeping the controller VM running.
        if disconnected and unplug=="source":
            if iso==0 and "ISO profile armed" in logs[0] and not b.token("state")["dctl"]&2:
                b.token("reset")
                b.token("enum")
                cfg = b.control(128,6,512,0,64)
                assert len(cfg)==41 and cfg[13]==0 and cfg[21:23]==bytes([1,2])
                b.control(0,9,1,0,0)
                iso=1
            elif iso==1 and "ISO alternate ready" in logs[0]:
                b.transfer("setup 0 "+pack("<BBHHH",1,11,1,0,0).hex())
                iso=2
            elif iso==2 and "ISO route active" in logs[0]:
                status=b.token("in 0")
                if status["result"]!="NAK":
                    assert status["result"]=="DATA" and not status["data"],status
                    iso=3
            elif iso==3:
                result=b.token("out 1 "+interval.hex())
                if result["result"]!="NAK":
                    assert result["result"]=="ACK",result
                    iso=4
            elif iso==4:
                result=b.token("in 1")
                if result["result"]!="NAK":
                    assert result["result"]=="DATA" and result["data"]==interval.hex(),result
                    print("PASS S3 alternate 1 and 37-byte ISO OUT to IN token loop")
                    iso=5
        # The VM writes the debug console one byte at a time.
        if disconnected and "PASS CONTROLLER " + finish in logs[0]:
            assert unplug!="source" or iso==5
            assert b.motion == a.source.motion == ["0003fe"]
            assert b.controls==a.source.controls and a.source.expected is None
            if direct:
                assert b.controls>=8 and b.descriptors=={1,2}, (b.controls,b.descriptors)
                print("PASS live device and configuration descriptors matched at both hosts")
            else:
                assert b.controls==4
            print("PASS two live descriptor reads, vendor OUT and short IN matched at both hosts")
            expected = [(ep, bytes(i*31 % 256 for i in range(n)).hex())
                        for n in (9, 58, 64) for ep in (1, 129)]
            assert b.bulk == expected, b.bulk
            assert a.source.bulk == [(ep+a.source.ep-1, data) for ep, data in expected], a.source.bulk
            print("PASS independent xHCI source", "01/81/82" if direct else "03/83/84", "mapped to 01/81/82")
            print("Receiver bulk OUT and IN equal at 9, 58 and 64 bytes. Interrupt IN", b.motion)
            print("PASS dual x86 + dual S3,", "vendor" if direct else "composite", "profile,",
                  "source" if unplug=="source" else "controller", "withdrawal")
            return
    raise TimeoutError("virtual USB link")


with ExitStack() as stack:
    try:
        test()
    finally:
        for name in ["controller", "receiver"]:
            p=Path(name+".txt")
            if p.exists():
                print(name, p.read_text())
