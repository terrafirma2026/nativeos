"""Describe QEMU PCI xHCI BARs as platform controllers, matching virt.h."""
import subprocess

def add_host(tree,slot):
    base = 0x10000000 + (slot-1)*0x1000000
    node = f"/usb${base:x}"
    subprocess.run(["fdtput","-c",tree,node],check=True)
    for name,kind,fields in [("compatible","s","rockchip,rk3588-dwc3"),("dr_mode","s","host"),
                             ("reg","x",f"0 {base:x} 0 10000"),("interrupts","x",f"0 {slot+3} 4")]:
        subprocess.run(["fdtput","-t",kind,tree,node,name,*fields.split()],check=True)
