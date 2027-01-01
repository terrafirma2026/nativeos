// ISA routes come from the MADT. Never rewrite an active IOAPIC entry.
#include "i8042.h"
extern void ps_vector(void);
static void ps_route(unsigned line){
    unsigned gsi=line,flags=0,n=u32le(boot_madt+4);
    for(unsigned pass=0;pass<2;pass++){
        for(unsigned i=44;i+2<=n;){
            const UINT8 *r=boot_madt+i;
            if(r[1]<2||r[1]>n-i)return;
            i+=r[1];
            if(!pass){
                if(r[0]==2&&r[1]>=10&&!r[2]&&r[3]==line){
                    gsi=u32le(r+4);flags=u16le(r+8);
                }
                continue;
            }
            if(r[0]!=1||r[1]<12||gsi<u32le(r+8))continue;
            unsigned base=u32le(r+4),pin=gsi-u32le(r+8);
            if(!base||(base&4095)||pin>119||!cache_mmio(base,4096))continue;
            volatile UINT32 *io=(void *)(UINTN)base;
            unsigned ver=pin_read(io,1);
            if(ver==~0u||pin>((ver>>16)&255))continue;
            unsigned id=irq_target(0),index=16+pin*2,lo=pin_read(io,index),hi=pin_read(io,index+1);
            if(id>=255||(lo&0x15000)!=PIN_MASK||(hi&0x10000)||(flags&3)==2||(flags&12)==8)return;
            unsigned route=VECTOR_PS2|((flags&3)==3?0x2000:0)|((flags&12)==12?0x8000:0);
            if(!pin_write(io,index+1,id<<24)||!pin_write(io,index,route)){
                pin_write(io,index,lo);
                pin_write(io,index+1,hi);
            }
            return;
        }
    }
}
static void ps_online(void){
    if(!clock_ready||!boot_madt||dma_guard.allows)return;
    if(boot_fadt&&boot_fadt[8]>=2&&!(boot_fadt[109]&2))return;
    UINT16 cs;
    __asm__ volatile("mov %%cs,%0":"=r"(cs));
    bsp_gate(VECTOR_PS2,cs,ps_vector);
    unsigned present=ps_start();
    if(present&1)ps_route(1);
    if(present&2)ps_route(12);
}
