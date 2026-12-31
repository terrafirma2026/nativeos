#include "board.h"
#include "tree.h"
#include "util.h"
static PiDevices hw;
uint64_t hz;
static uint64_t start;
uint64_t pi_ms(void){return (pi_ticks()-start)*1000/hz;}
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
    table[0]=(uintptr_t)low|3;
    for(unsigned i=0;i<512;i++)low[i]=((uint64_t)i<<21)|(i<IO_BASE/(1<<21)?0x705:i<32?0x709:0x401);
    // Release page tables to secondary CPUs before they enable translation.
    for(unsigned i=0;i<512;i+=8)
        __asm__ volatile("dc cvac,%0; dc cvac,%1"::"r"(table+i),"r"(low+i):"memory");
    __asm__ volatile("dsb sy":::"memory");
    enable_memory();
}
#include "workers.h"
#include "drivers/gpio/bcm2711.h"
#include "drivers/entropy/rng200.h"
static void uart_start(void){
    uintptr_t p=hw.uart;
    if(!p)return;
    if(hw.gpio){gpio_function(14,4);gpio_function(15,4);}
    write32(p+0x30,0);
    write32(p+0x24,26);write32(p+0x28,3);
    write32(p+0x2c,0x70);
    write32(p+0x44,0x7ff);
    write32(p+0x30,0x301);
}
void pi_log(const char *s){
    if(!hw.uart)return;
    uint64_t end=pi_ticks()+hz/10;
    while(*s){
        if(pi_ticks()>=end)return;
        if(!(read32(hw.uart+0x18)&32))write32(hw.uart,*s++);
    }
}
static volatile uint32_t mail[64] __attribute__((aligned(256)));
static void cache_mail(int clean){
    for(int i=0;i<64;i+=16)
        if(clean)__asm__ volatile("dc cvac,%0"::"r"(mail+i):"memory");
        else __asm__ volatile("dc ivac,%0"::"r"(mail+i):"memory");
    __asm__ volatile("dsb sy":::"memory");
}
static int property(const uint32_t *data,unsigned words){
    if(!hw.mbox||words>64)return 0;
    for(unsigned i=0;i<words;i++)mail[i]=data[i];
    mail[0]=words*4;
    uint32_t request=(uint32_t)(uintptr_t)mail|8;
    uint64_t end=pi_ticks()+hz;
    cache_mail(1);
    while(read32(hw.mbox+0x38)&0x80000000)if(pi_ticks()>=end)return 0;
    write32(hw.mbox+0x20,request);
    while(pi_ticks()<end){
        if(read32(hw.mbox+0x18)&0x40000000)continue;
        if(read32(hw.mbox)!=request)continue;
        cache_mail(0);
        return mail[1]==0x80000000;
    }
    return 0;
}
static Display framebuffer(void){
    unsigned w=1280,h=720;
    const uint32_t mode[]={0,0,0x40003,8,0,0,0,0x60001,4,0,0,0};
    int ok=property(mode,sizeof mode/4);
    hw.dma_mask&=ok&&mail[9]==0x80000004?mail[10]:0;
    if(ok&&display_geometry(mail[5],mail[6],mail[5],UINT64_MAX)){
        w=mail[5];h=mail[6];
    }
    const uint32_t request[]={0,0,
        0x48003,8,8,w,h,0x48004,8,8,w,h,0x48009,8,8,0,0,
        0x48005,4,4,32,0x48006,4,4,0,0x40001,8,4,4096,0,0x40008,4,0,0,0};
    if(property(request,sizeof request/4)&&mail[20]==32&&!(mail[33]&3)
       &&display_geometry(mail[5],mail[6],mail[33]/4,mail[29])){
        uintptr_t fb=mail[28]&0x3fffffff;
        if(fb>=0x4000000&&fb+mail[29]<=0x40000000)
            return (Display){(uint32_t *)fb,mail[5],mail[6],mail[33]/4,mail[24]==1};
    }
    pi_log("No framebuffer, using offscreen desktop\n");
    static uint32_t headless[1024*768];
    return (Display){headless,1024,768,1024,0};
}
unsigned pi_temperature(void){
    if(!hw.avs)return 0;
    uint32_t status=read32(hw.avs+0x200);
    if(!(status&(1<<16)))return 0;
    int64_t milli=hw.offset+(int64_t)hw.slope*(status&1023);
    return milli>0&&milli<150000?(milli+500)/1000:0;
}
PiDevice pi_device[24];
unsigned pi_count,pi_controller;
static void device(const char *name,uintptr_t base,unsigned cls,unsigned irq,const char *driver){
    if(base&&pi_count<sizeof pi_device/sizeof *pi_device)
        pi_device[pi_count++]=(PiDevice){name,driver,base,cls,irq,0};
}
#include "drivers/pci/bcm2711.h"
static void inventory(const void *dt){
    if(hw.gpio){
        device("GPIO",hw.gpio,0x080000,0,"BCM2711 GPIO");
        if(hw.act_pin){
            pi_activity(0);gpio_function(hw.act_pin,1);
            pi_log("Activity LED ready\n");
        }
    }
    if(hw.rng){
        rng_start();
        device("Hardware random generator",hw.rng,0x088000,0,"RNG200");
    }
    device("Arm interrupt controller",hw.gic,0x080000,0,"GICv2");
    device("Serial console",hw.uart,0x070000,hw.uart_irq,"PL011");
    device("SoC temperature",hw.avs,0x118000,0,"AVS");
    if(pi_temperature())pi_log("Thermal sensor ready\n");
    device("VideoCore mailbox",hw.mbox,0x030000,0,"VideoCore");
    device("microSD",hw.sd,0x080500,hw.sd_irq,"SDHCI");
    pi_controller=pi_count;
    device("USB OTG",hw.usb,0x0c0380,hw.usb_irq,NULL);
    device("Broadcom GENET",hw.genet,0x020000,hw.genet_irq,NULL);
    int node=-1;
    while((node=fdt_node_offset_by_compatible(dt,node,"brcm,bcm2711-pcie"))>=0){
        if(enabled_node(dt,node))pi_pcie(dt,node,reg_address(dt,node,0));
    }
}
static void gic_enable(unsigned id);
#include "header.h"
#include "drivers/usb/dwc2.h"
static int pi_ip_input(const uint8_t *,unsigned);
static void pi_link_lost(void);
#include "drivers/ethernet/genet.h"
#include "network.h"
static unsigned display_irq;
#include "interrupts.h"
// Firmware and the board description must both grant the channel.
volatile uint32_t *pi_display_channel(void){
    if(!hw.dma||!hw.cpu||!hw.gic)return NULL;
    while(hw.dma_mask){
        unsigned i=__builtin_ctz(hw.dma_mask);
        hw.dma_mask&=hw.dma_mask-1;
        volatile uint32_t *r=(void *)(hw.dma+256*i);
        if((r[0]&0xc00001f7)||r[1]||(r[8]&0x10000007))continue;
        display_irq=hw.dma_irq[i];
        gic_enable(display_irq);
        device("Framebuffer DMA",(uintptr_t)r,0x080100,display_irq,"BCM2711");
        return r;
    }
    return NULL;
}
uintptr_t pi_sd_port(void){
    if(hw.workspace!=1||!hw.sd||!hw.sd_irq||!hw.cpu||!hw.gic)return 0;
    gic_enable(hw.sd_irq);
    return hw.sd;
}
const char *pi_power(int off){
    if(!hw.pm)return "Power controller unavailable";
    uintptr_t p=hw.pm;
    uint32_t state=read32(p+0x20)&~0x555u;
    write32(p+0x20,0x5a000000|state|(off?0x555:0));
    write32(p+0x24,0x5a00000a);
    write32(p+0x1c,0x5a000020|(read32(p+0x1c)&~0x30u));
    __asm__ volatile("dsb sy":::"memory");
    for(;;)__asm__ volatile("wfi");
}
void pi_main(const void *tree){
    __asm__ volatile("mrs %0,cntfrq_el0":"=r"(hz));
    start=pi_ticks();
    if(!pi_discover(tree,&hw))return;
    uart_start();
    pi_log("NativeOS Pi 4 ARM64\n");
    inventory(tree);
    memory();
    PiBoard board={framebuffer(),hw.ram,hw.cpu_mask,hw.workspace,hw.usb_id};
    interrupts_start();
    workers_start();
    usb_start();
    genet_start();
    pi_desktop(&board);
}
