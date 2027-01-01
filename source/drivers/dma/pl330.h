// PL330 fixed-address peripheral bursts, one foreground owner per controller.
// The caller supplies non-cacheable program and sample memory and routes
// event 0 and the abort IRQ. No debugger commands are issued from the IRQ.
#pragma once
#include "core/dma.h"
typedef struct {
    uintptr_t base;
    EngineChannel channel;
    uint32_t ticket,requests;
    volatile int result;
} Pl330;
enum { PL330_BURST=32,PL330_PROGRAM=64 };
enum { PL330_TX,PL330_RX,PL330_RX_RING };

static int pl330_idle(uintptr_t b){
    return !((read32(b)|read32(b+0x100))&15)&&!(read32(b+0xd00)&1)&&
           !read32(b+0x30)&&!read32(b+0x34);
}
static int pl330_open(Pl330 *d,uintptr_t b){
    if(!b||channel_busy(&d->channel)||read32(b+0xfe0)!=0x30||
       read32(b+0xfe4)!=0x13||(read32(b+0xfe8)&15)!=4)return 0;
    uint32_t config=read32(b+0xe00),bus=read32(b+0xe14);
    unsigned width=bus&7,depth=((bus>>20)&1023)+1;
    if(!(config&1)||!(read32(b+0xe0c)&1)||width<2||width>4||
       (depth<<width)<PL330_BURST||!pl330_idle(b)||read32(b+32)||read32(b+36))return 0;
    for(unsigned i=1;i<=((config>>4)&7);i++)if(read32(b+0x100+i*8)&15)return 0;
    d->requests=read32(b+0xe10)&(~0u>>(31-((config>>12)&31)));
    if(!d->requests)return 0;
    d->base=b;
    return 1;
}
static uint8_t *pl330_mov(uint8_t *p,unsigned reg,uint32_t v){
    *p++=0xbc;*p++=reg;
    for(unsigned i=0;i<4;i++)*p++=v>>(8*i);
    return p;
}
// LP0 and LP1 each count 1..256 iterations. A remainder uses LP0 alone.
static uint8_t *pl330_loop(uint8_t *p,unsigned request,unsigned in,unsigned count){
    *p++=0x20;*p++=count-1;
    *p++=0x32;*p++=request; // WFPB
    if(in){*p++=0x27;*p++=request;*p++=0x0b;} // LDPB, STB
    else{*p++=0x07;*p++=0x2b;*p++=request;}  // LDB, STPB
    *p++=0x38;*p++=5;
    return p;
}
static void pl330_program(uint8_t *p,uint32_t src,uint32_t dst,unsigned bytes,unsigned request,unsigned in){
    // Both ends transfer eight 32-bit beats, non-secure, only RAM advances.
    uint32_t attr=(1u<<9)|(7u<<4)|(2u<<1);
    p=pl330_mov(p,0,src);
    p=pl330_mov(p,1,attr|(attr<<14)|(in?1u<<14:1u));
    unsigned n=bytes/PL330_BURST;
    request<<=3;
    *p++=0x35;*p++=request; // FLUSHP before the first request
    uint8_t *repeat=p;
    p=pl330_mov(p,2,dst);
    if(in==PL330_RX_RING){
        // Two equal periods. Publish each after writes reach memory, then
        // rewind DAR on the controller without restarting the peripheral.
        *p++=0x22;*p++=1;
        p=pl330_loop(p,request,1,n/2);
        *p++=0x13;*p++=0x34;*p++=0;
        *p++=0x3c;*p++=12;
        *p=0x28;p[1]=p-repeat; // LPFE
        return;
    }
    if(n>=256){
        *p++=0x22;*p++=(n>>8)-1;
        p=pl330_loop(p,request,in,256);
        *p++=0x3c;*p++=9;
    }
    if(n&255)p=pl330_loop(p,request,in,n&255);
    *p++=0x13;*p++=0x34;*p++=0;*p=0; // WMB, SEV 0, END
}
static int pl330_start(Pl330 *d,uint8_t *program,void *memory,unsigned bytes,
                       uint32_t fifo,unsigned request,unsigned in,uint64_t deadline){
    uintptr_t b=d->base,m=(uintptr_t)memory,p=(uintptr_t)program;
    if(!b||channel_busy(&d->channel)||!deadline||!fifo||request>=32||
       in>PL330_RX_RING||(in==PL330_RX_RING&&((bytes%(2*PL330_BURST))||bytes>512*PL330_BURST))||
       !(d->requests&(1u<<request))||(fifo&3)||(p&63)||(m&3)||
       !dma_range32(program,PL330_PROGRAM)||!dma_range32(memory,bytes)||
       (bytes&(PL330_BURST-1))||bytes>65536*PL330_BURST||
       (m<=p+PL330_PROGRAM-1&&p<=m+bytes-1)||!pl330_idle(b)||read32(b+32)||read32(b+36))return 0;
    pl330_program(program,in?fifo:m,in?m:fifo,bytes,request,in);
    d->result=0;
    write32(b+32,1);
    if(read32(b+32)!=1){write32(b+32,0);return 0;}
    d->ticket=channel_begin(&d->channel,deadline);
    dma_release();
    write32(b+0xd08,0x00a20000); // non-secure GO, channel 0
    write32(b+0xd0c,p);
    write32(b+0xd04,0);
    return 1;
}
static int pl330_irq(Pl330 *d){
    uintptr_t b=d->base;
    if(!b)return 0;
    int fault=read32(b+0x30)||read32(b+0x34);
    unsigned event=read32(b+0x28)&1;
    if(!event&&!fault)return 0;
    if(event)write32(b+0x2c,event);
    if(!fault&&!channel_live(&d->channel))return 0;
    dma_acquire();
    d->result=fault?-1:1;
    return 1;
}
// Coalesced interrupts can hide whole laps. DAR points into the half
// being filled, or one past the buffer while the channel rewinds.
static inline int pl330_period(Pl330 *d,const void *memory,unsigned bytes){
    int ready=1;
    if(!channel_live(&d->channel)||
       !__atomic_compare_exchange_n(&d->result,&ready,0,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return -1;
    uint32_t offset=read32(d->base+0x404)-(uintptr_t)memory;
    if(offset>bytes)return -1;
    return offset>=bytes/2&&offset<bytes?0:1;
}
static inline int pl330_period_valid(const Pl330 *d){
    dma_acquire();
    return !(read32(d->base+0x28)&1)&&!d->result;
}
static inline void pl330_halt(Pl330 *d){
    uintptr_t b=d->base;
    if(channel_active(&d->channel,d->ticket)&&!(read32(b+0xd00)&1)&&(read32(b+0x100)&15)){
        write32(b+0xd08,0x00010001); // KILL channel 0
        write32(b+0xd0c,0);
        write32(b+0xd04,0);
    }
}
// A completion event precedes END. Check the stopped channel after the
// peripheral drains. On a fault or unconfirmed stop the DMA pages stay owned.
static int pl330_end(Pl330 *d,int cancel){
    uintptr_t b=d->base;
    if(!channel_active(&d->channel,d->ticket))return 0;
    if(!d->result||cancel)pl330_halt(d);
    write32(b+0x2c,1);
    write32(b+32,0);
    if((cancel||d->result>0)&&d->result>=0&&pl330_idle(b)&&!read32(b+36)){
        dma_acquire();
        return channel_retire(&d->channel,d->ticket);
    }
    channel_cancel(&d->channel,d->ticket);
    return 0;
}
