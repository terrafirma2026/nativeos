// Repeat through the real ring and replay the submitted Valhall work
// against both mappings. No updates to the AS tables between frames.
static void check_frames(void){
    assert(lab_board_command("gpu on",6,1)==77&&!lab_board_command("gpu on",6,0));
    assert(lab_board_command("gpu off",7,1)==78&&!lab_board_command("gpu off",7,0));
    uint64_t initial=available;
    mc_stage(0);assert(strstr(queue_load(3),"scanout")&&!mc_route&&available==initial);
    enum { WORDS=832*480, PAGES=WORDS/1024 };
    static uint32_t expected[2][WORDS];
    for(unsigned i=0;i<2;i++){
        uint32_t *dst=arm_dma_pages(mali_slot,PAGES);
        assert(dst);
        test_planes[i]=(Display){dst,i?800:640,i?480:360,i?832:656,0};
        memset(dst,0xa5,WORDS*4);
    }
    memset(expected,0xa5,sizeof expected);
    uint64_t before=available;
    for(unsigned trial=0;trial<4;trial++){
        uint32_t *p=queue_boot(3),*go=p+7168,*gi=p+6144;
        uint64_t *sync=queue_run(p,0);
        uint64_t *gpu=(void *)(uintptr_t)mc[0x2440/4],*mcu=(void *)(uintptr_t)mc[0x2400/4];
        uint64_t *ring=(void *)(uintptr_t)mc_mapping(gpu,48,p[8192+4],1);
        uint64_t *in=(void *)(uintptr_t)mc_walk(mcu,48,p[8192+12]);
        uint64_t *out=(void *)(uintptr_t)mc_walk(mcu,48,p[8192+14]);
        if(trial==1)((uint32_t *)(uintptr_t)mc_walk(gpu,48,0x204000))[0]^=1;
        go[0]=17;go[2]=2;out[0]=in[0];queue_irq(1);
        if(trial==1)assert(!mali_frames&&gi[0]==16);
        else{
            assert(mali_frames==1&&mali_targets==3&&mali.due==UINT64_MAX);
            unsigned reads=mc_reads;
            mali_service();assert(mc_reads==reads);
            MaliDraw fills[MALI_DRAWS]={{.x=639,.y=359,.w=2,.h=1}};
            assert(!board_mali_submit(fills,1));
            fills[0].x=~0u;assert(!board_mali_submit(fills,1));
            fills[0].slot=2;assert(!board_mali_submit(fills,1));
            assert(!board_mali_submit(fills,MALI_DRAWS+1)&&in[0]==192);
            fills[0]=(MaliDraw){.w=16,.h=16,.stride=16,.offset=4990};
            assert(!board_mali_submit(fills,1));
            fills[0].offset=0;fills[0].stride=15;assert(!board_mali_submit(fills,1));
            fills[0].stride=~0u;assert(!board_mali_submit(fills,1));
            assert(in[0]==192);
            unsigned wraps=0;
            for(unsigned frame=0;frame<24;frame++){
                unsigned count=frame%2?5:MALI_DRAWS;
                for(unsigned i=0;i<count;i++){
                    unsigned slot=i&1,x=i*17,y=frame*13,w=i+1,h=3+(i%9);
                    uint32_t ink=0xa5011122u+frame*101+i;
                    unsigned stride=(i+frame)&1?16+frame:0,offset=4087;
                    unsigned bg=(0x34fe80u+i*17791u+frame*398375u)&0xffffff;
                    if(stride){w=16;h=16;}
                    fills[i]=(MaliDraw){slot,x,y,w,h,ink,bg,offset,stride};
                    for(unsigned j=0;j<h;j++)for(unsigned k=0;k<w;k++)
                        expected[slot][(y+j)*test_planes[slot].pitch+x+k]=
                            stride?tint(bg,ink,model_font[offset+j*stride+k]):ink;
                }
                uint64_t old=out[0];
                assert(board_mali_submit(fills,count)&&mali_frames==2&&in[1]==old);
                assert(!board_mali_submit(fills,count)&&in[0]>old&&in[0]-old<4096);
                if(trial==3){
                    now=mali.due;mali_service();
                    assert(mali_frames<0&&!mc_route);
                    csf_reset_model(before);mali_frames=0;break;
                }
                if(trial==2)board_mali_stop();
                queue_irq(1);assert(mali_frames==2); // stale group interrupt
                uint64_t cmds[512];
                unsigned words=(in[0]-old)/8;
                wraps+=(old&4095)+words*8>4096;
                for(unsigned i=0;i<words;i++)cmds[i]=ring[(old/8+i)&511];
                unsigned n=va_dispatch(gpu,cmds,words);
                assert(n+5<=words&&cmds[n]==((1ull<<56)|0x201000)&&
                       cmds[n+1]==((1ull<<56)|(2ull<<48)|1)&&cmds[n+2]>>56==3&&
                       cmds[n+3]>>56==51&&cmds[n+4]>>56==47);
                for(unsigned i=n+5;i<words;i++)assert(!cmds[i]);
                out[0]=in[0];queue_irq(1);assert(mali_frames==2);
                sync[0]++;go[0]^=1u<<28;queue_irq(1);
                assert(mc_updates==2&&board_mali_active());
                if(trial==2)break;
                assert(mali_frames==1&&gi[0]==go[0]&&mali.due==UINT64_MAX);
            }
            if(trial==3)continue;
            if(!trial){
                assert(wraps>=3);
                for(unsigned i=0;i<2;i++)
                    assert(!memcmp(test_planes[i].pixels,expected[i],WORDS*4));
                board_mali_stop();
            }
        }
        assert(!(gi[0]&7)&&!mali_frames);
        go[0]=gi[0];queue_irq(1);
        p[5120]=p[4096];csf_state(2);csf_state(0);
        queue_update();mc_complete(0x10000);mc_irq(0x20000,1);mc_irq(0x600,0);
        assert(available==before&&!mc_route&&!board_mali_active());
        assert(strstr(mali.result,trial==1?"mismatch":"stopped"));
    }
    for(unsigned i=0;i<2;i++){
        arm_dma_free(test_planes[i].pixels);test_planes[i]=(Display){0};
    }
    assert(available==initial);
    puts("PASS two Mali planes, 256 coverage values across pages, 24 batches, ring wrap, stale IRQ, bad probe, stop in flight and lost completion");
}
