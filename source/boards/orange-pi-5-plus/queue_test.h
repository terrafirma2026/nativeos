// Model AS1 and group 0 independently of the producer. Addresses come
// from the programmed tables and interfaces, never driver pointers.
static void queue_irq(unsigned flags){
    assert(mc[0x1008/4]==0x80000001&&mc_route==7);
    mc[0x1000/4]=flags;
    assert(mali_irq(124)&&!mc[0x1000/4]);
    mali_service();
}
static void queue_update(void){
    assert(mc[0x2468/4]==1&&mc[0x2008/4]==0x20003&&!mc[0x700/4]);
    mc[0x2468/4]=0;mc[0x2000/4]=0x20000;
    assert(mali_irq(125));
    mali_service();
}
#include "valhall_test.h"
static const char *queue_load(int job){
    uint32_t d[sizeof csf_fixture/4];
    memcpy(d,csf_fixture,sizeof d);d[14]=0x4010000;
    return board_csf_start((const void *)d,sizeof d,job);
}
static uint32_t *queue_boot(int job){
    mc_stage(0);mc_bells=0;
    assert(!strcmp(queue_load(job),"in progress"));
    mc_irq(0x600,1);mc_complete(0x10000);
    assert(mc_updates==2&&mc[0x2440/4]&&mc[0x2400/4]!=mc[0x2440/4]);
    queue_update();
    assert(mc[0x700/4]==2&&mc[0x2008/4]==3);
    csf_state(1);
    uint64_t *root=(void *)(uintptr_t)mc[0x2400/4];
    uint32_t *p=(void *)(uintptr_t)mc_walk(root,48,0x4000000);
    p[0]=0x04010000;p[2]=0x4004000;p[3]=0x4005000;p[4]=3;p[5]=4096;
    uint32_t *g=p+1024;
    g[1]=0x4006000;g[2]=0x4007000;g[5]=2;g[6]=64;
    g[16]=0x2083f;g[32]=0x1083f;g[33]=0x4008000;g[34]=0x4009000;
    return p;
}
static uint64_t *queue_run(uint32_t *p,int legacy){
    uint32_t *in=p+4096,*out=p+5120,*gi=p+6144,*si=p+8192;
    if(legacy)p[0]=0x03000000;
    csf_job();
    assert(mc_bells==1&&in[1]==260&&in[0]==260&&in[6]==0x33);
    out[0]=256;csf_job();assert(!gi[0]&&mc_bells==1);
    out[0]=260;csf_job();
    assert(mc_bells==2&&in[2]==1&&gi[0]==17&&gi[2]==2&&gi[8]==0x33&&gi[20]==1);
    assert(gi[13]==legacy&&gi[14]==!legacy&&si[0]==0x501&&si[1]==256);
    assert(si[6]==4096&&!si[5]&&!si[13]&&!si[15]&&si[14]==si[12]+4096);
    uint64_t *mcu=(void *)(uintptr_t)mc[0x2400/4],*gpu=(void *)(uintptr_t)mc[0x2440/4];
    uint64_t *put=(void *)(uintptr_t)mc_walk(mcu,48,si[12]);
    uint64_t *ring=(void *)(uintptr_t)mc_mapping(gpu,48,si[4],1);
    assert(put&&(put[0]==64||put[0]==192)&&!put[1]&&ring&&!mc_walk(gpu,48,si[12]));
    unsigned first=put[0]==64?0:va_dispatch(gpu,ring,put[0]/8);
    uint64_t regs[2]={0},*sync=NULL;
    int waited=0,barrier=0;
    for(unsigned i=first;i<put[0]/8;i++){
        uint64_t word=ring[i];
        unsigned reg=(word>>48)&255;
        switch(word>>56){
        case 0:assert(!word&&barrier);break;
        case 1:assert(reg==0||reg==2);regs[reg/2]=word&0xffffffffffffull;break;
        case 3:assert((unsigned)word==0xff0000);waited=1;break;
        case 51:
            assert(waited&&!sync&&((word>>32)&65535)==2&&(unsigned)word==1&&regs[1]==1);
            sync=(void *)(uintptr_t)mc_walk(gpu,48,regs[0]);
            assert(sync&&!sync[0]&&!sync[1]&&!mc_walk(gpu,48,regs[0]+16384));
            sync[0]+=regs[1];break;
        case 47:assert(sync);barrier=1;break;
        default:assert(0);
        }
    }
    assert(barrier);
    return sync;
}
#include "frame_test.h"
static void check_queue(void){
    assert(lab_board_command("gpu queue",9,1)==75&&!lab_board_command("gpu queue",9,0));
    uint64_t before=available;
    mc_stage(0);mc[6]=1;
    assert(strstr(queue_load(1),"AS1")&&available==before&&!mc_route);
    const unsigned bad[][2]={{4,0},{5,0xfffffff0},{1025,0x4004000},{1029,33},
        {1030,4},{1056,0x10002},{1057,0x400fff0},{1058,0x4008000},{7168,1}};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        uint32_t *p=queue_boot(1);p[bad[i][0]]=bad[i][1];csf_job();
        assert(!mc_bells&&strstr(mali.result,"interface"));csf_reset_model(before);
    }
    assert(lab_board_command("gpu blit",8,1)==76&&!lab_board_command("gpu blit",8,0));
    for(int i=0;i<2;i++){
        uint32_t *p=queue_boot(2);p[1056]=i?0x1013f:0x10826;csf_job();
        assert(!mc_bells&&strstr(mali.result,"interface"));csf_reset_model(before);
    }
    for(int i=0;i<13;i++){
        int blit=i>=8,bad_copy=i>=10;
        unsigned count=mali.count;
        uint32_t *p=queue_boot(1+blit),*gi=p+6144,*go=p+7168;
        uint64_t *sync=queue_run(p,i==1||i==9);
        if(blit){
            uint64_t *gpu=(void *)(uintptr_t)mc[0x2440/4];
            uint32_t *src=(void *)(uintptr_t)mc_mapping(gpu,48,0x203000,1);
            uint32_t *dst=(void *)(uintptr_t)mc_walk(gpu,48,0x204000);
            assert(src&&dst&&src!=dst&&src[0]!=src[1]&&src[0]!=src[40]);
            for(unsigned n=0;n<1024;n++)
                assert(dst[n]==(n/48<16&&n%48<32?src[n/48*40+n%48]:0xa5a5a5a5));
            if(bad_copy)dst[i==10?31:i==11?32:1023]^=1;
        }
        uint64_t *readback=(void *)(uintptr_t)mc_walk((void *)(uintptr_t)mc[0x2400/4],48,p[8192+14]);
        uint64_t due=mali.due;
        queue_irq(1);
        assert(mali.due==due&&gi[0]==17);
        go[0]=17;go[2]=2;go[3]=2;p[5122]=1;
        readback[0]=32;queue_irq(1);
        assert(mali.due==due&&gi[0]==17&&gi[3]==2);
        readback[0]=blit?192:64;sync[0]=0;queue_irq(1);
        assert(mali.due==due&&gi[0]==17);
        sync[0]=1;readback[1]=1;queue_irq(1);
        assert(mali.due==due&&gi[0]==17);
        readback[1]=0;
        if(i==2)sync[0]=2;
        if(i==3)sync[1]=1;
        if(i==4)p[9216]=1u<<31;
        if(i==5){mc[0x2000/4]=2;assert(mali_irq(125));mali_service();}
        else if(i==6){now=due;mali_service();}
        else queue_irq(1);
        if(i>=2&&i<=6){
            assert(strstr(mali.result,i==6?"timeout":"fault"));csf_reset_model(before);continue;
        }
        assert(gi[0]==16&&mc_bells==3&&!p[4098]&&mc_updates==2);
        if(i==7){now=mali.due;mali_service();csf_reset_model(before);continue;}
        go[0]=16;queue_irq(0x80000001);
        assert(mc_bells==4&&mc_updates==2);
        p[5120]=p[4096];csf_state(2);csf_state(0);
        assert(mc[0x2400/4]&&!mc[0x2440/4]&&available<before);
        queue_update();assert(mc_updates==4&&!mc[0x2400/4]);
        mc_complete(0x10000);mc_irq(0x20000,1);mc_irq(0x600,0);
        assert(!mc_route&&available==before&&mali.count==count+!bad_copy);
        assert(strstr(mali.result,bad_copy?"pixel mismatch":blit?"blit passed":"queue passed"));
    }
    check_frames();
    puts("PASS Valhall compute grid, shader execution model, image permissions, bad pixels and padding");
    puts("PASS CSF command decode, DMA fence, AS1, stream selection, late IRQ, faults and teardown");
}
