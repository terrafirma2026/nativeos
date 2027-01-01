// Identity map with one contiguous RAM span and a non-cacheable DMA pool.
_Static_assert(!((ARM_RAM_BASE|ARM_DMA_BASE|ARM_DMA_END)&0x1fffff),"2 MiB blocks");
_Static_assert(ARM_RAM_BASE<=ARM_IMAGE_BASE&&ARM_IMAGE_BASE<ARM_DMA_BASE&&ARM_DMA_BASE<ARM_DMA_END,
               "ARM64 image layout");
_Static_assert((ARM_RAM_BASE>>30)==((ARM_DMA_END-1)>>30)&&ARM_DMA_END<=1ULL<<36,"RAM bank");
static inline uint32_t read32(uintptr_t a){return *(volatile uint32_t *)a;}
static inline void write32(uintptr_t a,uint32_t v){*(volatile uint32_t *)a=v;}
static uint64_t table[512] __attribute__((aligned(4096)));
static uint64_t low[512] __attribute__((aligned(4096)));
static __attribute__((noinline)) void enable_memory(void){
    uint64_t control;
    __asm__ volatile("dsb sy; msr mair_el1,%1; msr tcr_el1,%2; msr ttbr0_el1,%3;"
        "isb; tlbi vmalle1; dsb sy; isb; mrs %0,sctlr_el1":"=r"(control):
        "r"(0x44ff00UL),"r"((1UL<<32)|(1UL<<23)|0x3519UL),"r"(table):"memory");
    control=(control|0x1005)&~2UL;
    __asm__ volatile("msr sctlr_el1,%0; isb"::"r"(control):"memory");
}
static void memory(void){
    // Cache the image and its low RAM. MMIO stays device memory.
    for(unsigned i=0;i<64;i++)table[i]=((uint64_t)i<<30)|0x401;
    // Split only the 1 GiB bank containing the image and its DMA pool.
    unsigned bank=ARM_RAM_BASE>>30;
    table[bank]=(uintptr_t)low|3;
    for(unsigned i=0;i<512;i++){
        uint64_t addr=((uint64_t)bank<<30)|((uint64_t)i<<21);
        low[i]=addr|(addr<ARM_RAM_BASE||addr>=IO_END?0x401:addr<IO_BASE?0x705:0x709);
    }
    // Release page tables to secondary CPUs before they enable translation.
    for(unsigned i=0;i<512;i+=8)
        __asm__ volatile("dc cvac,%0; dc cvac,%1"::"r"(table+i),"r"(low+i):"memory");
    __asm__ volatile("dsb sy":::"memory");
    enable_memory();
}
