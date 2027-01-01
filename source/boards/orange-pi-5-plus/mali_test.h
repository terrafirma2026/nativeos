// Interrupt-level register model, independent of GPU driver constants.
static uint64_t mc_mapping(uint64_t *root,unsigned bits,uint64_t va,int ro){
    uint64_t *pt=root;
    for(unsigned shift=bits>39?39:30;shift>=12;shift-=9){
        uint64_t pte=pt[(va>>shift)&511];
        if(!pte)return 0;
        if(shift==12){
            assert((pte&0xffffffff00000fffull)==(0x0060000000000e43ull|(ro?128:0)));
            return (pte&0xfffff000)|(va&4095);
        }
        assert((pte&4095)==3&&pte>=(uintptr_t)root+4096&&pte<(uintptr_t)root+8*4096);
        pt=(void *)(uintptr_t)(pte-3);
    }
    assert(0);
    return 0;
}
static uint64_t mc_walk(uint64_t *root,unsigned bits,uint64_t va){
    return mc_mapping(root,bits,va,0);
}
static void mc_tables(void){
    MaliVm v;
    uint8_t *p=arm_dma_pages(mali_slot,10);
    assert(p&&!mali_vm_init(&v,p+4,8,48)&&!mali_vm_init(&v,p,3,48));
    assert(!mali_vm_init(&v,p,8,31)&&!mali_vm_init(&v,p,8,49));
    void *a=p+8*4096,*b=p+9*4096;
    for(unsigned bits=32;bits<=48;bits++){
        uint64_t end=1ull<<bits;
        assert(mali_vm_init(&v,p,8,bits));
        assert(!mali_vm_data(&v,end,a)&&!mali_vm_data(&v,1,a));
        assert(!mali_vm_data(&v,0,p+4096)&&!mali_vm_data(&v,0,p+8*4096+1));
        assert(mali_vm_data(&v,0,a)&&mali_vm_data(&v,end-4096,b));
        assert(!mali_vm_data(&v,0,b));
        assert(mc_walk(v.root,bits,15)==(uintptr_t)a+15);
        assert(!mc_walk(v.root,bits,4096)&&!mc_walk(v.root,bits,end-4097));
        assert(mc_walk(v.root,bits,end-1)==(uintptr_t)b+4095);
    }
    assert(mali_vm_init(&v,p,4,48)&&mali_vm_data(&v,0x1ff000,a));
    assert(!mali_vm_data(&v,0x200000,b)&&v.used==4&&mc_walk(v.root,48,0x1ff000)==(uintptr_t)a);
    assert(mali_vm_data(&v,0x1fe000,b)&&mc_walk(v.root,48,0x1fe000)==(uintptr_t)b);
    assert(pages_put((uintptr_t)p));
    puts("PASS Mali 32-48 bit table walks, sparse mappings, table limits and address bounds");
}
static void mc_irq(unsigned flags,unsigned ready){
    assert(mc_route&&mali.due);
    mc[8]|=flags;
    mc[0x160/4]=ready;
    assert(!mali_irq(124)&&!mali_irq(125)&&mali_irq(126));
    assert(!mc[10]&&!mc[8]&&mali.event);
    mali_service();
}
static void mc_complete(unsigned status){
    assert(mc[0x2428/4]&&mc[0x2008/4]==0x10001&&(mc_route&3)==3&&mali.due);
    mc[0x2428/4]=0;
    mc[0x2000/4]|=status;
    assert(!mali_irq(126)&&mali_irq(125));
    assert(!mc[0x2000/4]&&!mc[0x2008/4]&&mali.event);
    mali_service();
}
static const char *mc_start(void){
    return mali_begin(&mali,mali_slot,NULL,0,0);
}
static void mc_stage(unsigned stage){
    memset(mc,0,sizeof mc);mc_updates=0;
    mc[0]=0xa8670005;mc[0x14/4]=0x2830;mc[0x18/4]=0xff;
    mc[0x100/4]=0x33;mc[0x120/4]=1;
    mali.phase=0;mali.event=0;mali.due=0;mali.result=NULL;
    if(!stage)return;
    assert(!strcmp(mc_start(),"in progress"));
    assert(mc[0x304/4]==31&&mc[10]==0x403&&mc[0x1a0/4]==1&&!mc[0x30/4]);
    if(stage==1)return;
    mc_irq(0x600,1);
    assert(mc[10]==3&&mc_updates==1&&mc[0x2400/4]==(uintptr_t)mali.vm.root);
    assert(mc_walk((void *)(uintptr_t)mc[0x2400/4],48,0x4000000)==(uintptr_t)scanout+16384);
    assert(!mc[0x2404/4]&&mc[0x2408/4]==0x4c&&mc[0x2430/4]==0x10001c6);
    assert(!mc[0x30/4]&&!mc[0x1e0/4]);
    if(stage==2)return;
    mc_complete(0x10000);
    assert(mc[10]==3&&mc_updates==2&&!mc[0x2400/4]&&!mc[0x2408/4]&&mc[0x2430/4]==1);
    if(stage==3)return;
    mc_complete(0x10000);
    assert(mc[10]==0x20003&&mc[0x30/4]==0x3304&&!mc[0x1e0/4]);
    if(stage==4)return;
    mc_irq(0x20000,1);
    assert(mc[10]==0x403&&mc[0x1e0/4]==1);
}
#include "csf_test.h"
static void check_mali(void *dt){
    uint64_t start=now;
    unsigned count=arm_count;
    mali=(MaliCsf){0};mc_reads=mc_writes=0;
    int n=fdt_node_offset_by_compatible(dt,-1,"rockchip,rk3588-mali");
    fdt32_t *clock=fdt_getprop_w(dt,n,"clocks",NULL);
    assert(clock);
    fdt32_t save=clock[5];clock[5]=clock[1];
    mali_discover(dt);
    assert(arm_count==count+1&&!mali.base&&!arm_device[count].driver);
    arm_count=count;clock[5]=save;
    fdt32_t *lines=fdt_getprop_w(dt,n,"interrupts",NULL);
    assert(lines);
    for(unsigned i=2;i<12;i+=4){
        save=lines[i];lines[i]=cpu_to_fdt32(1);
        mali_discover(dt);
        assert(arm_count==count+1&&!mali.base&&!arm_device[count].driver);
        arm_count=count;lines[i]=save;
    }
    mali_discover(dt);
    assert(arm_count==count+1&&mali.base==0xfb000000&&mali.irq==126);
    assert(mali_probe()&&!mc_reads);
    pmu[0x290/4]|=2;
    unsigned guards[]={0x14c,0x118,0x120,0x10c};
    for(unsigned i=0;i<4;i++){
        pmu[guards[i]/4]|=1;assert(mali_probe());pmu[guards[i]/4]&=~1u;
    }
    cru[0x908/4]=0x40;assert(mali_probe());cru[0x908/4]=0;
    cru[0xb08/4]=0x20;assert(mali_probe());cru[0xb08/4]=0;
    assert(!mc_reads&&!mc_writes);
    mc_stage(0);mc[0]=0xa8620005;
    assert(mali_probe()&&!arm_device[count].driver);
    mc_stage(0);mc[0x14/4]=0xffff;
    assert(mali_probe()&&!mc_writes);
    mc_stage(0);
    assert(!mali_probe()&&arm_device[count].driver);
    assert(lab_board_command("gpu check",9,1)==73&&!lab_board_command("gpu check",9,0));
    assert(lab_board_command("gpu",3,1)==53);
    mc_carry=1;
    assert(mali_cycles(&mali)==0x100000007ull);
    unsigned char msg[256]={0};
    unsigned used=board_gpu_report(msg,sizeof msg,0);
    assert(used<sizeof msg&&strstr((char*)msg,"a8670005")&&strstr((char*)msg,"shader cores 4"));
    assert(strstr((char*)msg,"GPU cycle counter 4294967303"));
    assert(board_gpu_report(msg,7,0)==7&&!mc_writes);
    unsigned busy[]={0x20,0x28,0x34,0x700,0x704,0x1008,0x2008,0x140,0x154,0x160,
                     0x220,0x240,0x2400,0x25e8,0x25f0};
    for(unsigned i=0;i<sizeof busy/sizeof *busy;i++){
        mc[busy[i]/4]=6;
        assert(!strcmp(mc_start(),"busy")&&!mc_writes&&!mc_route);
        mc[busy[i]/4]=0;
    }
    mc_tables();
    uint64_t before=available,block=pages_get(sizeof scanout/4096,1);
    assert(block&&strstr(mc_start(),"DMA")&&!mc_route&&!mc_writes&&!mali.vm.root);
    assert(pages_put(block));
    mc_fail=125;assert(strstr(mc_start(),"MMU IRQ")&&!mc_route&&!mc_writes);mc_fail=0;
    assert(mali.vm.root==(void *)scanout&&mali.vm.used==4);
    route_fail=1;assert(strstr(mc_start(),"IRQ")&&!mc_writes);route_fail=0;
    mc_drop=0x304;assert(strstr(mc_start(),"coherency")&&!mc_route);mc_drop=0;
    for(unsigned stage=1;stage<=5;stage++){
        mc_stage(stage);
        unsigned reads=mc_reads,writes=mc_writes;
        now=mali.due-1;mali_service();assert(reads==mc_reads&&writes==mc_writes);
        now++;mali_service();
        assert(!mc_route&&!mali.due&&strstr(mali.result,"timeout")&&!mali_irq(126));
        assert(strstr(mc_start(),"timeout"));
    }
    mc_stage(1);mc_irq(0x400,0);assert(!mc_route&&strstr(mali.result,"unexpected"));
    mc_stage(2);mc_complete(0x10001);
    assert(!mc_route&&strstr(mali.result,"fault")&&mc_updates==1&&!mc[0x30/4]);
    mc_stage(2);mc[0x2000/4]=0x10000;
    assert(mali_irq(125));mali_service();
    assert(!mc_route&&strstr(mali.result,"incomplete")&&mc_updates==1);
    mc_stage(1);mc[0x700/4]=1;mc_irq(0x600,1);
    assert(strstr(mali.result,"ownership")&&!mc_updates&&!mc_route);
    mc_stage(1);mc[0x2400/4]=4096;mc_irq(0x600,1);
    assert(strstr(mali.result,"ownership")&&mc[0x2400/4]==4096&&!mc_route);
    mc_stage(1);mc_drop=0x2430;mc_irq(0x600,1);mc_drop=0;
    assert(!mc_route&&strstr(mali.result,"failed")&&!mc_updates);
    mc_stage(2);mc_drop=0x2400;mc_complete(0x10000);mc_drop=0;
    assert(!mc_route&&strstr(mali.result,"failed")&&mc_updates==1);
    mc_stage(4);mc_irq(0x20001,1);assert(!mc_route&&strstr(mali.result,"fault"));
    mc_stage(5);mc_drop=0x304;mc_irq(0x600,0);mc_drop=0;
    assert(!mali.count&&strstr(mali.result,"restore")&&!arm_device[count].driver);
    mc_stage(1);cru[0x908/4]=16;
    unsigned reads=mc_reads;
    assert(mali_irq(126)&&!mc_route);mali_service();
    assert(!mali.due&&mc_reads==reads&&strstr(mali.result,"lost"));
    cru[0x908/4]=0;
    mc_stage(2);cru[0x908/4]=16;
    reads=mc_reads;
    assert(mali_irq(125)&&!mc_route);mali_service();
    assert(!mali.due&&mc_reads==reads&&strstr(mali.result,"lost"));
    cru[0x908/4]=0;
    mc_stage(5);mc_irq(0x600,0);
    assert(!mc_route&&!mc[0x304/4]&&!mali.due&&mali.count==1);
    assert(board_gpu_report(msg,sizeof msg,1)&&mali.due);
    mc_irq(0x600,1);mc_complete(0x10000);mc_complete(0x10000);mc_irq(0x20000,1);mc_irq(0x600,0);
    assert(mali.count==2&&!mali.due&&!mc[10]&&arm_device[count].driver);
    memset(msg,0,sizeof msg);
    assert(board_gpu_report(msg,sizeof msg-1,0)&&strstr((char*)msg,"MMU and L2 passed"));
    assert(pages_put((uintptr_t)mali.vm.root)&&available==before);
    mali.vm=(MaliVm){0};
    check_csf();
    pmu[0x290/4]&=~2u;arm_count=count;now=start;
    puts("PASS Mali-G610 discovery, ownership, AS0 and L2 IRQs, DMA reuse, lost power, faults and five timeouts");
}
