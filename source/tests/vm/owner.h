// Only the synthetic NVMe VM uses a gate. All three requests are queued
// before the BSP masks its own interrupts and authorises actual submissions.
static uint32_t vm_reader_go;
static int vm_reader_gate(void *ctx,unsigned events,Engine *turn){
    NvReader *r=ctx;
    if(!owner_word(&vm_reader_go)){
        turn->delay=ticks_us(100);
        return IO_PENDING;
    }
    if(!channel_busy(&r->lease))events=OWNER_SUBMIT;
    return reader_step(ctx,events,turn);
}
// A second, synthetic queue shares worker 1 with real emulated NVMe.
// Its own timer must run before the gate opens. No additional IRQ is sent.
static int vm_peer_step(void *ctx,unsigned events,Engine *turn){
    (void)ctx;
    if(events&OWNER_ALARM)return IO_DONE;
    turn->delay=ticks_us(100);
    return IO_PENDING;
}
static void vm_owner_check(void){
    uint64_t v[18];
    if(lab_dma(0,v)!=1||v[0]||v[1]!=15||v[2]||v[3]||lab_dma(13,v)!=0)
        stop("VM AP NVMe queue discovery");
    UINT64 mem=pages_get(16,0);
    if(!mem)stop("VM AP NVMe scratch");
    UINT8 *buf=(void *)(UINTN)mem;
    int length=lab_board(55,buf,1024);
    static const char label[]="Core 0 DMA channels";
    if(length<=0||length>=1024)stop("VM DMA report length");
    int found=0;
    for(unsigned i=0;i+sizeof(label)-1<=(unsigned)length;i++)
        if(eq(buf+i,(const UINT8 *)label,sizeof(label)-1)){found=1;break;}
    if(!found)stop("VM DMA summary");
    if(!lab_blocks(0,0,3*NV_READ_SECTORS,buf))stop("VM BSP reference");
    OwnerReply reply[3];
    for(unsigned i=0;i<3;i++){
        NvReader *r=nv_readers+i;
        if(r->hw.qid!=i+2||r->hw.ns!=nv.ns||r->hw.dma==(UINTN)nv.dma)
            stop("VM AP NVMe binding");
        r->owner.step=vm_reader_gate;
        if(!reader_post(i,i*NV_READ_SECTORS,NV_READ_SECTORS,reply+i)||
           reader_post(i,0,1,reply+i))stop("VM AP NVMe reservation");
    }
    static QueueOwner peer={.step=vm_peer_step};
    OwnerReply separate;
    if(!owner_bind(&peer,speed_pages[0])||!owner_post(&peer,&separate,ticks()+hz)||
       io_await(owner_join,&separate,&separate)!=IO_DONE||
       owner_replied(reply))stop("VM shared worker wake");
    if(lab_dma(2,v)!=-1||v[0]||v[3]!=14||nv_power_idle())stop("VM AP NVMe fence");
    UINT64 before=nv_irqs;
    __asm__ volatile("cli":::"memory");
    owner_publish(&vm_reader_go,1);
    UINT64 end=ordered_time()+hz;
    // VM-only negative control. No BSP ISR, ring service or engine turn.
    while((!owner_replied(reply)||!owner_replied(reply+1)||!owner_replied(reply+2))&&tick_before(ticks(),end))
        __asm__ volatile("pause");
    int ready=nv_irqs==before&&nv_workers_idle();
    __asm__ volatile("sti":::"memory");
    if(!ready)stop("VM AP completion depended on BSP");
    for(unsigned i=0;i<3;i++){
        NvReader *r=nv_readers+i;
        if(!owner_replied(reply+i)||r->owner.result!=IO_DONE||
           !owner_irqs(&r->owner)||r->reads!=1||r->pending||
           !eq(reader_data(r),buf+i*NV_GROUP_BYTES,NV_GROUP_BYTES))
            stop("VM AP NVMe DMA or local MSI-X");
        r->owner.step=reader_step;
    }
    // Repeated SQ and CQ phase wrap on parked cores. The buffer
    // size also forces a short PRP on every second workspace transfer.
    for(unsigned i=0;i<3;i++){
        if(lab_dma(2+i,v)!=1||v[0]!=1+i)stop("VM AP NVMe selection");
        for(unsigned j=0;j<11;j++){
            unsigned n=(j&1)?17:NV_READ_SECTORS;
            if(!lab_blocks(0,i*NV_READ_SECTORS,n,buf+3*NV_GROUP_BYTES)||
               !eq(buf+3*NV_GROUP_BYTES,buf+i*NV_GROUP_BYTES,n*512))
                stop("VM routed workspace read");
        }
        if(!lab_dma(0,v)||v[13+i]!=12||v[2]||v[3])stop("VM AP NVMe counters");
    }
    if(lab_dma(1,v)!=1||v[0]||!nv_power_idle()||!pages_put(mem))
        stop("VM AP restore BSP");
}
static UINT8 vm_routes[2][512];
static unsigned vm_route_done;
static void vm_client_read(void){
    unsigned i=executing==&remote_job;
    if(nv_selected_reader()!=i+1||!lab_blocks(0,0,1,vm_routes[i]))
        stop("VM per-client reader");
    vm_route_done|=1u<<i;
}
static void vm_client_check(void){
    uint64_t v[18];
    if(lab_dma(6,v)!=1||lab_dma(11,v)!=1||v[0]||v[16]!=1||v[17]!=2)
        stop("VM per-client assignment");
    uint64_t a=v[13],b=v[14];
    // Hold both devices until both foreground requests have parked.
    owner_publish(&vm_reader_go,0);
    for(unsigned i=0;i<2;i++)nv_readers[i].owner.step=vm_reader_gate;
    if(!task_start(&desktop_job,&desktop_job,vm_client_read)||
       !task_start(&remote_job,&remote_job,vm_client_read))stop("VM start client reads");
    Engine turn={ticks(),hz};
    io_advance(&turn);
    NvWait writer={0},same={.shared=1,.core=1};
    if(nv.reserved!=12||!desktop_job.wait||!remote_job.wait||
       nv_admit(&writer)!=IO_PENDING||nv_admit(&same)!=IO_PENDING||
       lab_dma(1,v)!=-1)stop("VM AP concurrent reservations");
    owner_publish(&vm_reader_go,1);
    UINT64 end=ticks()+hz;
    while(vm_route_done!=3&&tick_before(ticks(),end)){
        engine_dispatch();
        if(vm_route_done!=3)engine_wait(end,0);
    }
    if(vm_route_done!=3||!eq(vm_routes[0],vm_routes[1],512)||
       u16le(vm_routes[0]+510)!=0xaa55||lab_dma(1,v)!=1||
       v[0]||v[16]||v[17]||v[13]!=a+1||v[14]!=b+1||!nv_queue_idle())
        stop("VM concurrent results");
    for(unsigned i=0;i<2;i++)nv_readers[i].owner.step=reader_step;
}
