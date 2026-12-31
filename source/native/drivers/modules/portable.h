// i686 and AArch64 run position-independent local USB drivers in the
// foreground. The payload uses the same offsets as the x64 loader.
#pragma once
typedef struct {uint8_t *code,*data,*scratch;} NxSpace;
static void nx_release(NxSpace *s){
    if(s->code)pages_put((uintptr_t)s->code);
    *s=(NxSpace){0};
}
static int nx_allocate(NxSpace *s,const uint8_t *code,unsigned n,unsigned entry,int scratch){
    uint8_t *base=(void *)(uintptr_t)pages_aligned(2*NX_MAX/4096+scratch,0,NX_MAX/4096);
    if(!base)return 0;
    *s=(NxSpace){base,base+NX_MAX,base+2*NX_MAX};
    if(!nx_unpack(base,code,n,entry)){nx_release(s);return 0;}
    __builtin_memset(s->scratch,0,scratch*4096);
#ifdef __aarch64__
    uint64_t ctr;
    __asm__ volatile("mrs %0,ctr_el0":"=r"(ctr));
    unsigned size=nx_u16(code+4)+1;
    for(unsigned i=0;i<size;i+=4u<<((ctr>>16)&15))
        __asm__ volatile("dc cvau,%0"::"r"(base+i):"memory");
    __asm__ volatile("dsb ish":::"memory");
    for(unsigned i=0;i<size;i+=4u<<(ctr&15))
        __asm__ volatile("ic ivau,%0"::"r"(base+i):"memory");
    __asm__ volatile("dsb ish; isb":::"memory");
#endif
    return 1;
}
static int nx_call(NxSpace *s,unsigned entry){
    return ((int (*)(void))(s->code+entry))();
}
