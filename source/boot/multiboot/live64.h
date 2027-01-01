#include "drivers/board/rtc_cmos.h"
#include "../clock_calibration.h"
static Canvas mb_canvas;
static Area mb_ring __attribute__((aligned(4096)));
static EFI_MEMORY_DESCRIPTOR mb_map[EXTENTS];
static unsigned mb_count;
static void mb_extent(uint64_t start,uint64_t pages){
    if(mb_count==EXTENTS)mb_fail("RAM map too large");
    if(start<(1ULL<<32)&&pages>((1ULL<<32)-start)/4096){
        uint64_t low=((1ULL<<32)-start)/4096;
        mb_extent(start,low);
        mb_extent(1ULL<<32,pages-low);
        return;
    }
    mb_map[mb_count++]=(EFI_MEMORY_DESCRIPTOR){.Type=EfiConventionalMemory,
        .Attribute=EFI_MEMORY_WB,.PhysicalStart=start,.NumberOfPages=pages};
}
static void mb_clock(void){
    CpuId max=cpu_leaf(0,0);
    if(max.a>=0x15){
        CpuId c=cpu_leaf(0x15,0);
        hz=tsc_rate(c.a,c.b,c.c);
        if(hz)return;
    }
    BootClock clock={0};
    clock.port=boot_pm_port(boot_fadt,&clock.ref);
    if(!clock.port)mb_fail("Missing ACPI PM timer");
    BootSample start=boot_reference(&clock);
    for(unsigned i=0;i<100000;i++){
        BootSample end=boot_sample(&clock);
        if((hz=boot_pm_rate(clock.ref,&start,end)))return;
    }
    mb_fail("TSC calibration failed");
}
static void mb_processors(void){
    unsigned bsp=cpu_leaf(1,0).b>>24;
    topology_add(&cpu_topology,(CpuLocation){.apic=bsp});
    const UINT8 *m=boot_madt;
    if(!m)return;
    unsigned n=u32le(m+4);
    for(unsigned off=44;off+2<=n;){
        const UINT8 *r=m+off;
        if(r[1]<2||r[1]>n-off)return;
        if(!r[0]&&r[1]>=8&&(u32le(r+4)&1)&&r[3]!=bsp)
            topology_add(&cpu_topology,(CpuLocation){.core=cpu_topology.count,.apic=r[3]});
        off+=r[1];
    }
    // SIPI vectors have to live in conventional RAM below 1 MiB.
    for(unsigned i=0;i<info.length;i+=info.stride){
        const uint8_t *p=info.map+i;
        uint64_t a=mb64(p),limit=a+mb64(p+8);
        if(mb32(p+16)!=1||a>=0xa0000||limit<a)continue;
        if(limit>0xa0000)limit=0xa0000;
        if(a<0x10000)a=0x10000;
        for(a=(a+4095)&~4095ULL;a+4096<=limit;a+=4096){
            unsigned reserved=0;
            for(unsigned j=1;j<info.count;j++)
                if(a>=info.reserved[j].first&&a<info.reserved[j].end)reserved=1;
            if(reserved)continue;
            if(!worker_page(a))return;
        }
    }
}
static void mb_exception(void){mb_fail("CPU exception");}
void multiboot_main(uint8_t *mb){
    mb_log("NativeOS x86-64\n");
    mb_parse(mb,cpu_physical_bits());
    acpi_root(info.root);
    acpi_power_prepare();
    if(cpu_leaf(0x80000000,0).a>=0x80000004)cpu_brand((uint8_t*)hardware.processor);
    mb_clock();
    PcTime t;
    if(boot_fadt&&!(boot_fadt[109]&32)&&rtc_sample(&t))
        wall_seed((EFI_TIME){.Year=t.year,.Month=t.month,.Day=t.day,.Hour=t.hour,
            .Minute=t.minute,.Second=t.second},ticks());
    mb_processors();
    gpu_fb[gpu_count++]=(GpuSurface){.mode=screen,.bytes=(uint64_t)screen.pitch*screen.height*4};
    canvas_init((uint32_t*)&mb_canvas);
    if(info.wall){
        outputs.wall_w=1920;outputs.wall_h=1080;canvas_background(info.wall);
    }
    ring=&mb_ring;
    if(info.catalog_size&&info.catalog_size<=sizeof seed_data){
        cp(seed_data,info.catalog,info.catalog_size);
        seed_size=info.catalog_size;
    }
    mb_memory(mb_extent);
    boot_pages=((uintptr_t)image_end-0x200000+4095)/4096+worker_count;
    if(info.wall)boot_pages+=1920*1080*4/4096;
    // Multiboot supplies no IDT. Set a non-returning exception gate first.
    static UINT32 vectors[32][4] __attribute__((aligned(16)));
    for(unsigned i=0;i<32;i++)bsp_gate(i,24,mb_exception);
    cp((UINT8*)vectors,(UINT8*)bsp_vectors,sizeof vectors);
    TablePtr idt={sizeof vectors-1,(UINTN)vectors};
    __asm__ volatile("lidt %0; outb %%al,$0x21; outb %%al,$0xa1"::"m"(idt),"a"(255):"memory");
    mb_log("Starting drivers\n");
    native_start(mb_map,sizeof(*mb_map)*mb_count,sizeof(*mb_map));
}
