// Retain every successful word. An empty entropy pool yields immediately.
typedef struct {UINT64 *words;unsigned used;} SeedRequest;
static int seed_step(void *ctx){
    SeedRequest *r=ctx;
    while(r->used<32/sizeof(UINTN)){
        UINT8 ok;
        UINTN word;
        __asm__ volatile("rdseed %0; setc %1":"=r"(word),"=qm"(ok)::"cc");
        if(!ok)return IO_PENDING;
        __builtin_memcpy((UINT8 *)r->words+r->used++*sizeof word,&word,sizeof word);
    }
    return IO_DONE;
}
static int new_seed(UINT64 seed[4]){
    if(cpu_leaf(0,0).a<7||!(cpu_leaf(7,0).b&(1u<<18)))return 0;
    SeedRequest r={seed,0};
    if(seed_step(&r)==IO_DONE)return 1;
    if(park_probe(seed_step,&r,NULL,ticks()+ticks_ms(10),ticks_us(20))==IO_DONE)return 1;
    for(unsigned i=0;i<4;i++)((volatile UINT64 *)seed)[i]=0;
    return 0;
}
