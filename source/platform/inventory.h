// Small immutable system facts collected before firmware tables go away.
// PCI functions and USB slots remain owned by their respective drivers.
#ifndef NATIVE_INVENTORY_H
#define NATIVE_INVENTORY_H
enum { MODULE_LIMIT=16,HW_PCI_LIMIT=128,HW_USB_LIMIT=255 };
typedef struct {char slot[28];uint64_t bytes;unsigned speed;} MemoryModule;
static struct {
    char processor[49];
    const char *mapping;
    MemoryModule modules[MODULE_LIMIT];
    unsigned count,incomplete,pci_incomplete;
    uint64_t installed;
} hardware;
static char manufacturer[48],model_name[64];
// SMBIOS DSP0134 section 7.18, type 17. Do not infer capacity from the
// page allocator. Empty slots, unknown sizes and truncated records differ.
static inline MemoryModule *memory_record(const uint8_t *p,unsigned length){
    if(length<14||p[0]!=17)return NULL;
    unsigned size=p[12]|(unsigned)p[13]<<8;
    if(!size)return NULL;
    if(hardware.count==MODULE_LIMIT){hardware.incomplete=1;return NULL;}
    MemoryModule *m=hardware.modules+hardware.count++;
    if(size==0x7fff){
        if(length>=32){
            uint64_t mb=p[28]|(unsigned)p[29]<<8|(unsigned)p[30]<<16|(unsigned)(p[31]&127)<<24;
            m->bytes=mb<<20;
        }
    }else if(size!=0xffff)m->bytes=(uint64_t)(size&32767)<<(size&32768?10:20);
    if(!m->bytes)hardware.incomplete=1;
    if(length>=34){
        unsigned speed=p[32]|(unsigned)p[33]<<8;
        if(speed!=0xffff)m->speed=speed;
    }
    hardware.installed+=m->bytes;
    return m;
}
#endif
