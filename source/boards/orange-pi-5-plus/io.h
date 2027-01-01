// DWC3 host mode exposes native xHCI registers without a PCI function.
#define XHCI_PLATFORM_MMIO
static volatile uint8_t *mapped(Device *d,unsigned index,unsigned bytes){
    return !index&&bytes<=d->length[0]?(volatile uint8_t *)(uintptr_t)d->bar[0]:NULL;
}
static int usb_irq_start(Device *d,unsigned *mode,IntxSource *pin,volatile UINT32 *reg){
    if(!board_usb_irq(d->key,reg))return 0;
    pin->line=d->key;
    *mode=IRQ_INTX;
    return 1;
}
static int usb_irq_stop(Device *d,unsigned *mode,IntxSource *pin){
    if(*mode&&!board_usb_irq(d->key,NULL))return 0;
    *mode=0;
    return 1;
}
#include "../../boot/arm64/usb.h"
#include "ui/adapters/snapshot.h"
#include "drivers/gpu/rga2.h"
// Only a local request opens the standard workspace snapshot. No file
// handle or cached file buffer survives the handoff to the device driver.
static const char *board_csf_command(int job){
    if(board_mali_active())return "Use gpu off first";
    const char *path="/workspace/firmware/mali_csffw.bin";
    unsigned a[3];
    if(!ws_idle()||ws_stat(path,0,a)||a[2]||!a[0]||a[0]>ARM_DMA_END-ARM_DMA_BASE||
       (a[1]&0170000)!=0100000)return "Cannot read /workspace/firmware/mali_csffw.bin";
    uint64_t base=pages_get((a[0]+4095)/4096,0);
    if(!base)return "Insufficient memory for CSF image";
    uint8_t *data=(void *)(uintptr_t)base;
    const char *result=program_read(path,data,a[0])==a[0]?
        board_csf_start(data,a[0],job):"CSF read failed or file changed";
    pages_put(base);
    if(board_mali_active()&&graphics.render!=rk_render)rk_bind();
    return result;
}
static void board_io_start(void){
    board_video(&screen,dma_pages);
    int visible=screen.pixels!=NULL;
    if(!visible){
        uint32_t *ram=(uint32_t *)(uintptr_t)pages_get(1024*768/1024,0);
        if(!ram)stop("No display memory");
        screen=(Display){ram,1024,768,1024,0};
        arm_log("Offscreen desktop\n");
    }
    arm_surfaces(visible);
    board_net_start(dma_pages);
    usb_online(hosts,host_count?hosts:NULL,host_first);
}
