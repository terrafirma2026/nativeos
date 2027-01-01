#pragma once
// Driver-owned records live for the boot, like the DMA queue owners. The BSP
// alone adds/removes bindings. Each CPU reads only its own published chain.
typedef struct IntxSource IntxSource;
struct IntxSource {
    IntxSource *next,**owner;
    volatile UINT32 *status,*mask,*io;
    volatile UINT64 *events;
    UINT32 key,id,index,low,high,active;
    volatile UINT32 *pending,*route;
    UINT32 bit;
};
IntxSource *intx_bsp;

// No PCI configuration accesses or I/O APIC selector writes in the ISR.
// Mask just the requesting function. W1C causes remain for its driver.
__attribute__((target("general-regs-only"),noinline))
int intx_dispatch(IntxSource *first){
    int fired=0;
    for(IntxSource *s=first;s;s=s->next){
        if(!__atomic_load_n(&s->active,__ATOMIC_ACQUIRE))continue;
        // Registration runs on core zero. Only a remote handler can race it.
        int remote=s->owner!=&intx_bsp;
        UINT32 enabled=1;
        if(remote&&!__atomic_compare_exchange_n(&s->active,&enabled,2,0,
                                               __ATOMIC_ACQUIRE,__ATOMIC_RELAXED))continue;
        UINT32 status=*s->status;
        if(status&&status!=~0u){
            // xHCI IMAN has IP and IE in the same word. QuZ uses separate
            // cause and enable bitmaps. Never echo IP when disabling IE.
            int iman=s->status==s->mask;
            UINT32 mask=iman?status:*s->mask;
            if(mask!=~0u&&(iman?(status&3)==3:!!(status&mask))){
                *s->mask=iman?status&~3u:0;
                (void)*s->mask;
                if(s->events){
                    if(s->route)++*s->route;
                    ++*s->events;
                }
                if(s->pending)*s->pending|=s->bit;
                fired=1;
            }
        }
        if(remote)__atomic_store_n(&s->active,1,__ATOMIC_RELEASE);
    }
    return fired;
}
