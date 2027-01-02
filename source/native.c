// x64 desktop composition. Both loaders enter native_start with a memory map.
#define DISPLAY_SIMD 1
#include <efi.h>
#include <efilib.h>
#include "network/wire.h"
#ifdef NATIVE_MULTIBOOT
#include "display/frame.h"
#else
#include "display/gop.h"
#endif
#include "core/engine.h"
#include "core/timers/tsc.h"
#include "core/timers/ordered.h"
#ifdef NATIVE_TRACE
#include "core/trace.h"
#endif
#define NATIVE_BSP_QUEUE
#include "core/timers/timer.h"
#include "core/io.h"
extern volatile UINT64 clock_irqs,foreground_irqs;
#define DISPLAY_WAKE() (clock_irqs+foreground_irqs)
#define DISPLAY_DUE() (timers.head&&timer_near(ticks()))
#include "drivers/gpu/output.h"
static void web_request(void);
#define STORE_ONLINE_REFRESH() web_request()
static int native_x64_run(const unsigned char *,unsigned,unsigned,int *);
#define NATIVE_X64_HOST 1
#include "network/host.h"
NetworkHost net_host;
#include "apps/x64/image.h"
static const char *nx_reason;
static char nx_output[NX_OUTPUT_SIZE];
#include "ui/panel.h"
#ifdef NATIVE_MULTIBOOT
#include "boot/x86/multiboot/info.h"
#endif

static void stop(const char *why) __attribute__((noreturn));
static void stop(const char *why){
#ifdef NATIVE_VM_TEST
    for(const char *a=why;*a;a++)__asm__ volatile("outb %0,$0xe9"::"a"(*a));
#endif
    note(why);
    for(;;)__asm__ volatile("cli; hlt");
}
static void fence(void){__asm__ volatile("mfence":::"memory");}
#include "core/memory/pages.h"
#define LIFE_NOW() ticks()
#include "core/lifecycle.h"
#include "core/task.h"
static void save_frequency(unsigned target);
#include "core/cpu/telemetry.h"
#include "core/memory/cache.h"
#include "core/memory/dma_pages.h"
static int device_dma_ready(void){return policy.root!=0;}
#include "drivers/network/ethernet/controller.h"
static unsigned nv_selected_reader(void);
static int nv_workers_idle(void);
static int nv_worker_read(unsigned core,uint32_t rel,unsigned count,uint8_t *dst);
#define NV_WORKER_IDLE nv_workers_idle
#define NV_WORKER_SELECTED nv_selected_reader
#define NV_WORKER_READ nv_worker_read
#include "drivers/pci/scan.h"
#include "drivers/storage/nvme/storage.h"
#include "drivers/gpu/firmware.h"
#include "ui/adapters/displays.h"
#include "drivers/gpu/layout.h"
static int gpu_switching(void);
static void gpu_detect_later(void);
static const char *gpu_name(const Device *d);
static void save_display(void);
static void save_mode(unsigned id,unsigned millihz);
static void save_desktop(void);
static void save_sound(void);
static int recall_display(MonitorList *list);
static void restore_display(void);
static const char *settings_warning;
#include "platform/acpi_tables.h"
#include "platform/reset.h"
#ifndef NATIVE_MULTIBOOT
#include "boot/x86/efi/bootvars.h"
#endif
#include "platform/iommu.h"
#include "platform/remap.h"
#include "core/cpu/cores.h"
#include "core/cpu/port.h"
#include "ui/adapters/telemetry.h"
static UINT8 console_keys[64];
static int provisioned;
static int keys_present(void){
    const UINT8 empty[32]={0};
    return !eq(console_keys,empty,32)&&!eq(console_keys+32,empty,32);
}
#include "core/interrupts/device_irq.h"
#include "drivers/pci/pin.h"
#include "core/interrupts/intx.h"
#include "core/interrupts/routes.h"
#include "network/session.h"
#include "drivers/storage/nvme/nv_irq.h"
#include "drivers/storage/nvme/owners.h"
#include "platform/platform.h"
#include "drivers/audio/hda.h"
#include "drivers/network/wifi/radio.h"
#include "core/host.h"
void *native_pages(unsigned n){return (void*)(UINTN)pages_get(n,0);}
void native_release(void *p){pages_put((UINTN)p);}
#include "core/timers/calendar.h"
#include "apps/pins.h"
#include "dev/cc.h"
#include "packages/store.h"
#include "network/web.h"
#include "ui/desktop/saver.h"
#include "drivers/usb/xhci/irq.h"
#ifdef NATIVE_MULTIBOOT
#define usb_log mb_log
#endif
#include "drivers/usb/xhci/xhci.h"
#include "drivers/audio/router.h"
#include "drivers/bind.h"
#include "ui/adapters/native.h"
#include "ui/adapters/usb.h"
#include "boot/x86/display_cache.h"
#include "core/memory/large.h"
#include "drivers/gpu/driver.h"
#include "drivers/gpu/intel/video.h"
#include "drivers/gpu/virtio.h"
#include "ui/adapters/settings.h"
#define INFER_X64 1
#include "inference/engine.h"
#include "services/reports/model.h"
#include "services/board.h"
static int module_shutdown(void);
static void module_irq_dispatch(void);
#include "drivers/stop.h"
#include "drivers/input/route.h"
#include "core/dispatch.h"
#ifndef NATIVE_PORTABLE
#include "services/reports/cycles.h"
#endif
#include "apps/x64/runtime.h"
static void boot_desktop(void);
#include "drivers/engine.h"
#include "network/dhcp.h"
#ifdef NATIVE_VM_TEST
#include "tests/vm/boot.h"
#endif
static __attribute__((cold)) void boot_desktop(void){
    settings_load();
#ifdef NATIVE_PORTABLE
    if(!lab_enabled){
        settings_warning="Installed volume unavailable. Check drive and partition identity.";
        store_status="Installed volume unavailable. No changes saved.";
    }
#endif
    places_start();
    ui_begin();
    bench_turn=benchmark_turn;
#ifdef NATIVE_MULTIBOOT
    mb_log("Desktop ready\n");
    if(clock_ready)mb_log("APIC ready\n");
    if(worker_count&&workers_complete())mb_log("Workers online\n");
#endif
    boot_loading=0;
}
static void run(void) __attribute__((noreturn));
static void run(void){
    simd_setup(&boot_simd);
    copy_select(boot_simd.verified);
    pixel_select(boot_simd.verified);
    start_network_clock();
    clock_begin();
    drivers_detect();
    ui_first_frame();
    io_start();
    clock_prepare();
    iommu_manage();
    hardware.mapping=dma_guard.mode;
#if defined(NATIVE_VM_TEST) && defined(VM_IOMMU)
    vm_remap_handoff();
#endif
    drivers_online();
#ifdef NATIVE_VM_TEST
    vm_usb_start();
    while(boot_loading){
        engine_dispatch();
        if(boot_loading)engine_wait(0,0);
    }
    vm_check();
#endif
    live_frames=1;
    WiredService net={0};
    wired_start(&net);
    for(;;){
        engine_dispatch();
        UINT64 deadline=wired_step(&net);
        engine_wait(deadline,nic_key&&!net.starting);
    }
}
#include "boot/x86/start.h"
#ifdef NATIVE_MULTIBOOT
#include "boot/x86/multiboot/live64.h"
#else
#include "boot/x86/efi/entry.h"
#endif
