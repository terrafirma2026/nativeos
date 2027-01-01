"""Shared QEMU display fixtures for Live and installed ARM desktops."""
import json, socket, subprocess

def screens(tree,dual,enabled=False):
    fb="/chosen/framebuffer@48000000"
    extra="/chosen/framebuffer@49000000"
    def add(node,addr,width,height,stride):
        subprocess.run(["fdtput","-c",tree,node],check=True)
        def prop(key,kind,*values):
            subprocess.run(["fdtput","-t",kind,tree,node,key,*map(str,values)],check=True)
        prop("compatible","s","simple-framebuffer")
        prop("reg","x",0,addr,0,"300000" if width==1024 else "200000")
        for key,value in (("width",width),("height",height),("stride",stride)):
            prop(key,"i",value)
        prop("format","s","x8r8g8b8")
        prop("status","s","okay" if enabled else "disabled")
    # fdtput prepends siblings.
    if dual:add(extra,"49000000",800,600,3264)
    add(fb,"48000000",1024,768,4096)
    return fb,extra

def connect(tmp):
    control=socket.socket(socket.AF_UNIX)
    control.settimeout(8)
    control.connect(str(tmp/"qmp"))
    reader=control.makefile("rb")
    assert "QMP" in json.loads(reader.readline())
    def qmp(cmd, **args):
        control.sendall(json.dumps({"execute": cmd,"arguments": args}).encode()+b"\n")
        while True:
            msg = json.loads(reader.readline())
            if "event" in msg:
                continue
            assert "return" in msg, msg
            return msg["return"]
    qmp("qmp_capabilities")
    return control,qmp
