#include "pci_modes.h"
#include "target.h"
static UINT32 irq_cap(UINT32 key,unsigned at){
    return at>=64&&at<=244&&!(at&3)?pci_read(key,at):~0u;
}
// Resolve a contiguous group once per operation, before touching any slot.
static volatile UINT32 *msix_span(const Device *d,UINT32 cap,unsigned first,unsigned count){
    unsigned slots=((cap>>16)&2047)+1;
    if((cap&255)!=17||first>=slots||!count||count>slots-first)return NULL;
    UINT32 t=pci_read(d->key,d->msix+4),bir=t&7;
    if(bir>=6)return NULL;
    UINT64 base=pci_base(d,bir),off=(UINT64)(t&~7u)+16*first,len=16*count;
    if(base<0x100000||base>=0x7fff00000000ULL||d->length[bir]<off+len||
       !cache_mmio(base+off,len))return NULL;
    return (volatile UINT32 *)(UINTN)(base+off);
}
static volatile UINT32 *device_msix_slot(const Device *d,unsigned index){
    if(!d)return NULL;
    UINT32 cap=irq_cap(d->key,d->msix);
    return (cap>>30)==2?msix_span(d,cap,index,1):NULL;
}
static int device_msix_target(volatile UINT32 *entry,unsigned id,UINT16 vector){
    UINT32 address=0xfee00000u|(id<<12);
    entry[3]=1;
    if(!(entry[3]&1))return 0;
    entry[0]=address;entry[1]=0;entry[2]=vector;
    return entry[0]==address&&!entry[1]&&entry[2]==vector;
}
static int msix_unmask(volatile UINT32 *entry){
    entry[3]=0;
    return !(entry[3]&1);
}
// Queue owners publish the queue before unmasking this slot. Slot zero
// stays with the controller's admin vector on the boot CPU.
static volatile UINT32 *device_queue_vector(const Device *d,unsigned slot,unsigned core){
    if(!core||!slot||!d||pci_read(d->key,0)!=d->id)return NULL;
    unsigned id=irq_target(core);
    if(id>=255)return NULL;
    volatile UINT32 *entry=device_msix_slot(d,slot);
    return entry&&device_msix_target(entry,id,VECTOR_QUEUE)?entry:NULL;
}
// Conventional MSI has different data offsets for 32- and 64-bit targets.
static int msi_unmask(UINT32 key,unsigned at,unsigned control){
    if(!(control&256))return 1;
    unsigned mask=at+((control&128)?16:12);
    pci_write32(key,mask,pci_read(key,mask)&~1u);
    return !(pci_read(key,mask)&1);
}
static __attribute__((cold)) int msi_install(UINT32 key,unsigned at,unsigned control,unsigned id,UINT16 vector){
    unsigned size=12+((control&128)?4:0)+((control&256)?8:0);
    if((control&1)||id>=255||vector<32||vector>=255||at<64||(at&3)||at>256-size)return 0;
    unsigned data=at+((control&128)?12:8);
    UINT32 address=0xfee00000u|(id<<12);
    pci_write32(key,at+4,address);
    if(control&128)pci_write32(key,at+8,0);
    pci_write16(key,data,vector);
    if(pci_read(key,at+4)!=address||((control&128)&&pci_read(key,at+8))||
       (pci_read(key,data)&65535)!=vector)return 0;
    pci_write16(key,at+2,(control&~0x70u)|1);
    if(((pci_read(key,at)>>16)&0x71)==1)return IRQ_MSI;
    pci_write16(key,at+2,control);
    return 0;
}
// One capability snapshot per setup attempt. Never reuse it across reset.
typedef struct {UINT32 msi,msix;} IrqCaps;
static __attribute__((cold)) int device_irq_available(const Device *d,IrqCaps *caps){
    if(!d||pci_read(d->key,0)!=d->id)return 0;
    unsigned x=d->msix,m=d->msi;
    UINT32 xc=x?irq_cap(d->key,x):0,mc=m?irq_cap(d->key,m):0;
    if((x&&(xc&0x800000ff)!=17)||(m&&(mc&0x100ff)!=5))return 0;
    if(caps)*caps=(IrqCaps){mc,xc};
    return 1;
}
// Bind a driver's MSI-X slots to one service vector, or use one MSI.
// Zero slots explicitly requests conventional MSI. Never take a live route.
static __attribute__((cold)) int device_messages(Device *d,UINT16 vector,unsigned slots,int allow_msi){
    unsigned id=irq_target(0);
    IrqCaps caps;
    if(id>=255||vector<32||vector>=255||slots>2048||!device_irq_available(d,&caps)||
       !(pci_read(d->key,4)&2))return 0;
    UINT32 key=d->key;
    unsigned x=d->msix,m=d->msi;
    volatile UINT32 *table=msix_span(d,caps.msix,0,slots);
    if(table){
        unsigned c=caps.msix>>16;
        pci_write16(key,x+2,c|0xc000);
        if((pci_read(key,x)>>30)==3){
            unsigned i=0;
            while(i<slots&&device_msix_target(table+4*i,id,vector))i++;
            if(i==slots){
                pci_write16(key,x+2,(c|0x8000)&~0x4000);
                if((pci_read(key,x)>>30)==2)return IRQ_MSIX;
            }
        }
        pci_write16(key,x+2,c);
        return 0;
    }
    return allow_msi&&m?msi_install(key,m,caps.msi>>16,id,vector):0;
}
static __attribute__((cold)) int device_interrupts(Device *d,unsigned mode,unsigned slots,int enable){
    if(!d)return 0;
    unsigned x=mode==IRQ_MSIX,at=x?d->msix:d->msi;
    if(!at||(!x&&mode!=IRQ_MSI)||pci_read(d->key,0)!=d->id)return 0;
    UINT32 cap=irq_cap(d->key,at),c=cap>>16;
    if((cap&255)!=(x?17:5))return 0;
    if(!enable){
        unsigned bit=x?0x8000:1;
        pci_write16(d->key,at+2,c&~bit);
        return !((pci_read(d->key,at)>>16)&bit);
    }
    if(!x)return (c&1)&&msi_unmask(d->key,at,c);
    volatile UINT32 *table=msix_span(d,cap,0,slots);
    if((c>>14)!=2||!table)return 0;
    for(unsigned i=0;i<slots;i++)if(!msix_unmask(table+4*i))return 0;
    return 1;
}
