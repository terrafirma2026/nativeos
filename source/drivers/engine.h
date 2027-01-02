// Native driver lifecycle. Platform memory, clocks and IRQ routing must
// exist before devices can take ownership. Never wait for a network lease.
#include "modules/runtime.h"
#include "modules/installed.h"
#include "modules/check.h"

// After PCI discovery and display cache setup, before the first frame.
static void drivers_detect(void){
    gpu_start();
    decoder_register(&skl_decoder);
    drivers_probe();
}

// Startup uses the same resumable stack as later local file actions.
// USB ownership and the Ethernet PHY can progress during NVMe validation.
static __attribute__((cold)) void driver_mount(void){
    virtio_display_start();
    storage_start();
    turbo_state=start_turbo(platform_power_allowed(nv.stage,nv.id));
    cpu_monitor_start();
#ifdef NATIVE_VM_TEST
    UINT64 before_ap=idle_waits;
    if(!clock_ready||!before_ap||!nv_irqs)stop("VM storage before alarm or MSI");
    speed_init(1);
    if(idle_waits==before_ap)stop("VM AP timer wake");
#else
    speed_init(0);
#endif
    performance_init();
    panel.freq_limit=frequency_limit();
    nv_bind_workers();
    store_init();
    driver_restore();
    bt_storage_online();
    boot_desktop();
}
// The I/O task stack and DMA translations are live. Queue each xHCI
// controller independently, even when no Ethernet device is present.
static void drivers_online(void){
    ps_online();
    drivers_attach();
    if(!task_start_pages(&desktop_job,&desktop_job,driver_mount,32))driver_mount();
}
