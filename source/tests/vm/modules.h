// Exercise installed drivers on two independent QEMU EDU PCI functions.
// The files are compiled on the target and only touch the disposable disk.
#ifdef VM_IOMMU
#include "remap.h"
#endif
#define VM_MODULE HOME_PATH "/driver.nx64"
static void vm_driver_build(const char *example,const char *source){
    note_reset();
    terminal_driver(example);
    if(!pad.dirty)stop("VM driver example unavailable");
    if(source)copy_text(pad.text,sizeof pad.text,source);
    note_command(NOTE_CMD_BUILD);
    if(pad.prompt!=NOTE_SAVE||!pad.executable)stop("VM driver build");
    copy_text(pad.name,sizeof pad.name,VM_MODULE);
    note_confirm();
    if(pad.prompt||!ws_idle())stop("VM driver file");
    note_reset();
    desktop_key(HID_W,MOD_CTRL);vm_elapsed_pump();
}
// QEMU EDU raises a real MSI on a write to 0x60. The loaded driver,
// rather than the test harness, reads and acknowledges the cause.
static void vm_module_irq(void){
    vm_driver_build("example edu",
        "#include <driver.h>\nint main(void){"
        "driver_bind(ND_PCI,\"EDU IRQ\");driver_match(0x1234,0x11e8);"
        "driver_pci_irq(ND_IRQ_MSI,0,0,0);unsigned e=driver_event();"
        "if(e==ND_IDENTIFY)return 0;"
        "if(e==ND_ATTACH){driver_state[0]=driver_pci_info()->bar_lo;return !driver_state[0];}"
        "volatile unsigned *bar=(volatile unsigned *)(unsigned long long)driver_state[0];"
        "if(e==ND_IRQ_READY)return driver_input()!=ND_IRQ_MSI;"
        "if(e==ND_REQUEST)bar[24]=1;"
        "if(e==ND_IRQ||e==ND_DETACH){unsigned cause=bar[9];bar[25]=cause;"
        "if(e==ND_IRQ&&cause==1)driver_state[1]++;}"
        "return 0;}");
    terminal_driver("load " VM_MODULE);
    terminal_driver("load " VM_MODULE);
    Module *a=module_get(1),*b=module_get(2);
    if(!a||!b||a->irq!=IRQ_MSI||b->irq!=IRQ_MSI||a->channel==b->channel)
        stop(term.lines[(term.written+95)%96]);
#ifdef VM_IOMMU
    DmaDomain *domain[2]={vm_domain(a),vm_domain(b)};
    if(domain[0]==domain[1]||!vm_mapped(domain[0],a->image.space.scratch)||
       !vm_mapped(domain[1],b->image.space.scratch))stop("VM IRQ DMA domain");
#endif
    for(unsigned i=0;i<2;i++){
        Module *m=i?b:a;
        terminal_driver(i?"run 2":"run 1");
        UINT64 until=ticks()+ticks_ms(150);
        while(module_get(i+1)==m&&!module_mail(&m->image)->state[1]&&tick_before(ticks(),until))
            engine_dispatch();
        if(module_get(i+1)!=m||module_mail(&m->image)->state[1]!=1||
           (!i&&module_mail(&b->image)->state[1]))stop("VM PCI interrupt delivery");
        terminal_driver(i?"unload 2":"unload 1");
        if(module_get(i+1))stop("VM PCI interrupt unload");
#ifdef VM_IOMMU
        if(domain[i]->root||domain[i]->users||dma_guard.failed)stop("VM IRQ DMA release");
#endif
    }
    if(modules.count||ws_change(13,VM_MODULE,NULL))stop("VM PCI interrupt cleanup");
}
static void vm_modules(void){
    vm_driver_build("example pci",NULL);
    terminal_driver("load " VM_MODULE);
    Module *a=module_get(1);
    if(!a||a->image.profile!=ND_PCI||!begins(a->image.status,"SMBus ")||
       (a->device->class_rev>>16)!=0x0c05)stop("VM PCI match");
    terminal_driver("run 1");
    if(module_get(1)!=a||!begins(a->image.status,"SMBus "))stop("VM PCI query");
    terminal_driver("unload 1");
    if(modules.count)stop("VM PCI unload");
    terminal_driver("install " VM_MODULE);
    a=module_get(1);
    if(!a||a->install!=1||ws_change(13,VM_MODULE,NULL))stop("VM persistent driver install");
    Device *original=a->device;
    terminal_driver("unload 1");
    unsigned revision=original->class_rev;
    original->class_rev^=1;
    driver_restore();
    if(modules.count)stop("VM stale driver identity");
    original->class_rev=revision;
    driver_restore();
    a=module_get(1);
    if(!a||a->device!=original||a->install!=1)stop("VM saved driver restore");
    terminal_driver("uninstall 1");
    driver_restore();
    if(modules.count||installed_drivers.present[0])stop("VM PCI cleanup");
    int before_check=term.written;
    terminal_driver("check");
    if(modules.count||!same_text(term.lines[(term.written+95)%96],
        "Driver check | passed 2 | skipped 1 | failed 0")){
        for(int i=before_check%96;i!=term.written%96;i=(i+1)%96){
            for(const char *s=term.lines[i];*s;s++)__asm__ volatile("outb %0,$0xe9"::"a"(*s));
            __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)'\n'));
        }
        stop("VM PCI diagnostics");
    }
    vm_driver_build("example edu",NULL);
    UINT64 before=available;
    terminal_driver("load " VM_MODULE);
    a=module_get(1);
    if(!a)stop(term.lines[(term.written+95)%96]);
    terminal_driver("load " VM_MODULE);
    Module *b=module_get(2);
    if(!b)stop(term.lines[(term.written+95)%96]);
    if(a->device==b->device||a->image.space.code==b->image.space.code||a->image.space.data==b->image.space.data||
       a->image.space.scratch==b->image.space.scratch)stop("VM driver resource alias");
    terminal_driver("load " VM_MODULE);
    if(modules.count!=2||!same_text(term.lines[(term.written+95)%96],"No free matching device."))
        stop("VM driver exclusive claim");
    if(!same_text(a->image.status,"BAR verified")||!same_text(b->image.status,"BAR verified")||
       module_mail(&a->image)->state[0]!=0x4e440001||
       module_mail(&b->image)->state[0]!=0x4e440001)stop("VM direct EDU attach");
    PciInfo p={0};
    if(!module_inventory(a->device-devices,&p)||p.generation!=a->image.generation||
       p.irq||p.status!=DEVICE_READY||!same_text(p.driver,"EDU BAR"))stop("VM driver inventory");
    terminal_driver("run 1");
    if(module_get(1)!=a||!same_text(a->image.status,"BAR verified")||
       module_mail(&a->image)->state[0]!=0x4e440002)stop("VM driver run");
    terminal_driver("run 2");
    if(module_get(2)!=b||!same_text(b->image.status,"BAR verified")||
       module_mail(&b->image)->state[0]!=0x4e440002)stop("VM second driver run");
#ifdef VM_IOMMU
    DmaDomain *da=vm_domain(a),*db=vm_domain(b);
    void *scratch=a->image.space.scratch;
    if(da==db||!vm_mapped(da,scratch)||!vm_mapped(db,b->image.space.scratch)||
       vm_mapped(db,scratch)||vm_mapped(da,b->image.space.scratch))stop("VM DMA ownership");
#endif
    unsigned old=a->image.generation;
    terminal_driver("replace 1 " VM_MODULE);
    if(module_get(1)!=a||a->image.generation<=old||
       !same_text(a->image.status,"BAR verified"))stop("VM driver replacement");
#ifdef VM_IOMMU
    if(!vm_mapped(da,a->image.space.scratch)||vm_mapped(da,scratch))stop("VM DMA replacement");
#endif
    old=a->image.generation;
    if(ws_change(13,VM_MODULE,NULL))stop("VM driver remove");
    vm_driver_build("example edu","#include <driver.h>\nint main(void){"
        "driver_bind(ND_EDU,\"Decline\");return driver_event()==ND_ATTACH;}");
    terminal_driver("replace 1 " VM_MODULE);
    if(module_get(1)!=a||a->image.generation!=old||
       !same_text(term.lines[(term.written+95)%96],"Driver declined the event."))
        stop("VM driver failed replacement");
    terminal_driver("run 1");
    if(module_get(1)!=a||!same_text(a->image.status,"BAR verified")||
       module_mail(&a->image)->state[0]!=0x4e440002u)stop("VM driver state");
    terminal_driver("unload 2");
    if(module_get(2)||modules.count!=1)stop("VM driver unload");
#ifdef VM_IOMMU
    if(db->root||db->users||dma_guard.failed)stop("VM DMA retirement");
#endif
    terminal_driver("run 1");
    if(module_shutdown()!=1||module_get(1)||modules.count||
       available!=before||ws_change(13,VM_MODULE,NULL))stop("VM driver release");
    vm_module_irq();
    vm_driver_build("example sata",NULL);
    terminal_driver("load " VM_MODULE);
    a=module_get(1);
    if(!a)stop(term.lines[(term.written+95)%96]);
    if(a->image.profile!=ND_SATA||!a->image.status[0])stop("VM driver SATA");
    terminal_driver("run 1");
    terminal_driver("unload 1");
    if(modules.count||ws_change(13,VM_MODULE,NULL))stop("VM driver sensor cleanup");
}
#undef VM_MODULE
