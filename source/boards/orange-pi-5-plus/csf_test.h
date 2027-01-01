// Synthetic section directory with inert data. The model supplies MCU
// replies through the DMA pages, and never executes the payload.
static const uint32_t csf_fixture[]={
    0xc3f13a6e,1,0,0,68,
    0x1800,5,0,4096,68,72,
    0x1800,0xc0000003,0x4000000,0x4004000,0,0,
    0x12345678
};
static const char *csf_load(void){
    return board_csf_start((const void *)csf_fixture,sizeof csf_fixture,0);
}
static void csf_job(void){
    assert(mc_route==7&&mc[0x1008/4]==0x80000000);
    mc[0x1000/4]=0x80000000;
    assert(mali_irq(124)&&!mc[0x1000/4]&&!mc[0x1008/4]);
    mali_service();
}
static void csf_state(unsigned state){
    mc[0x704/4]=state;
    mc[8]|=1u<<19;
    assert(mali_irq(126));
    mali_service();
}
static volatile uint32_t *csf_boot(void){
    mc_stage(0);mc_bells=0;
    assert(!strcmp(csf_load(),"in progress")&&mc_route==7);
    assert(!mc[0x700/4]);
    mc_irq(0x600,1);
    assert(mc_updates==1&&!mc[0x700/4]);
    uint64_t *root=(void *)(uintptr_t)mc[0x2400/4];
    uint64_t *l1=(void *)(uintptr_t)(root[0]-3);
    uint64_t *l2=(void *)(uintptr_t)(l1[0]-3);
    uint64_t *l3=(void *)(uintptr_t)(l2[0]-3);
    assert((l3[0]&0xffffffff00000fffull)==0xec3&&!l3[1]);
    const uint32_t *code=(void *)(uintptr_t)(l3[0]&0xfffff000);
    assert(code[0]==0x12345678&&!code[1]&&!code[1023]);
    volatile uint32_t *p=(void *)(uintptr_t)mc_walk(root,48,0x4000000);
    assert(p==mali.fw.shared&&!p[0]&&!p[4095]&&!mc_walk(root,48,0x4004000));
    mc_complete(0x10000);
    assert(mc[0x700/4]==2&&mc[0x2008/4]==1&&!mc_bells);
    csf_state(1);
    assert(!mc_bells&&mc_updates==1);
    p[0]=0x04010001;p[2]=0x4001000;p[3]=0x4002000;
    return p;
}
static void csf_reset_model(uint64_t before){
    assert(!mc_route&&!mali.due&&mali.fw.vm.root&&available<before);
    assert(mali.phase==MALI_FENCED);
    mali_fw_drop(&mali.fw);
    assert(available==before);
}
#include "queue_test.h"
static void check_csf(void){
    assert(lab_board_command("gpu csf",7,1)==74&&!lab_board_command("gpu csf",7,0));
    uint64_t before=available;
    mc_stage(0);
    const unsigned cases[][2]={{0,0},{1,0x100},{4,19},{4,76},{5,0},{5,0x1700},{5,0x1805},
        {8,1},{9,72},{10,73},{12,3},{12,0xc0000007},{13,0},{14,0x4000001},{14,0xff000000}};
    for(unsigned i=0;i<sizeof cases/sizeof *cases;i++){
        uint32_t d[sizeof csf_fixture/4];
        memcpy(d,csf_fixture,sizeof d);d[cases[i][0]]=cases[i][1];
        unsigned writes=mc_writes;
        assert(strstr(board_csf_start((const void *)d,sizeof d,0),"layout"));
        assert(!mc_route&&available==before&&mc_writes==writes);
    }
    uint32_t overlap[25];
    memcpy(overlap,csf_fixture,sizeof csf_fixture);
    overlap[4]=92;overlap[9]=92;overlap[10]=96;
    memcpy(overlap+17,overlap+5,24);
    assert(strstr(board_csf_start((void *)overlap,96,0),"layout")&&available==before);
    uint64_t arena=pages_get(IO_PAGES,1);
    assert(arena&&strstr(csf_load(),"DMA")&&!mc_route&&pages_put(arena));
    mc_fail=124;assert(strstr(csf_load(),"Job IRQ")&&!mc_route&&available==before);mc_fail=0;
    for(int legacy=0;legacy<2;legacy++){
        volatile uint32_t *p=csf_boot(),*in=p+1024,*out=p+2048;
        if(legacy){
            p[0]=0x01010000;out[0]=256;
            mc[0x704/4]=0;
            csf_job();assert(!mc_bells);
            csf_state(1);
        }else csf_job();
        assert(mc_bells==1&&in[0]==(legacy?0:256)&&in[1]==256);
        assert(!strcmp(csf_load(),"in progress")&&mali.fw.shared==p);
        csf_job(); // stale acknowledgement
        assert(mc_bells==1);
        out[0]=in[0];csf_job();
        assert(mc_bells==2&&in[0]==(legacy?1:0x1100));
        if(legacy){
            mc[0x704/4]=2;now=mali.due;mali_service();
        }else{
            csf_state(2);assert(mc[0x700/4]==2);
            out[0]=in[0];csf_job();
        }
        assert(!mc[0x700/4]&&mc_updates==1&&available<before);
        csf_state(0);
        assert(mc_updates==2&&!mc[0x2400/4]);
        mc_complete(0x10000);mc_irq(0x20000,1);
        assert(available<before);
        mc_irq(0x600,0);
        assert(!mc_route&&available==before&&strstr(mali.result,"ping passed"));
    }
    for(unsigned i=0;i<4;i++){
        volatile uint32_t *p=csf_boot();
        if(i>0)csf_job();
        if(i>1){p[2048]=256;csf_job();}
        if(i>2){p[2048]=0x1100;csf_state(2);}
        now=mali.due;mali_service();
        assert(strstr(mali.result,"timeout")&&mc_updates==1);
        csf_reset_model(before);
    }
    volatile uint32_t *p=csf_boot();p[3]=p[2];csf_job();
    assert(strstr(mali.result,"interface")&&!mc_bells);csf_reset_model(before);
    p=csf_boot();p[2]=0x3ffffff;csf_job();
    assert(strstr(mali.result,"interface"));csf_reset_model(before);
    p=csf_boot();p[3]=0x4003ff0;csf_job();
    assert(strstr(mali.result,"interface"));csf_reset_model(before);
    csf_boot();mc[0x2000/4]=1;assert(mali_irq(125));mali_service();
    assert(strstr(mali.result,"fault")&&!mc[0x700/4]);csf_reset_model(before);
    csf_boot();csf_state(3);
    assert(strstr(mali.result,"fatal"));csf_reset_model(before);
    csf_boot();cru[0x908/4]=16;
    unsigned reads=mc_reads;
    assert(mali_irq(124));mali_service();cru[0x908/4]=0;
    assert(mc_reads==reads&&strstr(mali.result,"lost"));csf_reset_model(before);
    check_queue();
    puts("PASS CSF sections, DMA permissions, boot, ping, stale IRQ, halt, disable and lost power");
}
