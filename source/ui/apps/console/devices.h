#include "core/interrupts/pci_modes.h"
// IDs describe this snapshot. Port paths remain stable across slot reuse.
static void terminal_devices(const char *arg){
    topology_sync(ui_media());
    unsigned total=hw_tree.board+hw_tree.count,id=0;
    while(*arg>='0'&&*arg<='9'&&id<=total)id=id*10+(*arg++-'0');
    if(*arg||id>total){terminal_line("Usage: devices [first ID]");return;}
    char line[112],*p=number(line,hw_topology()->count);
    p=number(append_text(p," CPUs   "),hw_tree.board);
    p=number(append_text(p," " HW_BUS "   "),hw_tree.count);
    copy_text(append_text(p," USB   DMA mapping: "),32,hardware.mapping?hardware.mapping:"Unknown");
    terminal_line(line);
    if(hardware.installed&&!hardware.incomplete){
        number(append_text(line,"Installed memory (MiB): "),hardware.installed>>20);
        terminal_line(line);
    }
    if(!id)id=1;
    unsigned end=id+8;
    for(;id<=total&&id<end;id++){
        p=number(append_text(line,"#"),id);
        unsigned parent=hw_tree.link[id].parent;
        if(parent)p=number(append_text(p," <- #"),parent);
        p=append_text(p,"   ");
        if(id<=hw_tree.board){
            PciInfo d=hw_pci(id-1);
            p=hw_address(p,d.address);
            copy_text(append_text(p,"   "),44,device_pci_type(d));
            terminal_line(line);
            p=copy_text(append_text(line,"   "),29,d.driver?d.driver:"No driver");
            p=append_text(append_text(p," / "),device_pci_status(d.status));
#ifdef NATIVE_ARM64
            if(d.irq)p=number(append_text(p," / GIC "),d.irq);
#else
            if(d.irq)p=append_text(append_text(p," / "),irq_name(d.irq));
#endif
            if(d.dma_bits)number(append_text(p," / DMA"),d.dma_bits);
        }else{
            UsbInfo u=attached_usb(id-hw_tree.board-1);
            if(!u.port){terminal_line("   Disconnected");continue;}
            p=device_port(p,u);
            append_text(append_text(p,"   "),device_usb_type(u));
            terminal_line(line);
            p=append_text(append_text(line,"   "),device_usb_driver(u));
            p=append_text(append_text(p," / "),device_usb_status(u));
            number(append_text(p," / Host #"),u.controller+1);
        }
        terminal_line(line);
    }
    if(id<=total){number(append_text(line,"Next: devices "),id);terminal_line(line);}
    else if(hw_tree.overflow)terminal_line("USB inventory limit reached.");
}
