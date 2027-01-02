// Exercise the real mailbox, completion IPI and foreground dispatcher.
static int vm_infer_result;
static void vm_inferred(void *ctx,int status){
    if(ctx!=&vm_infer_result||vm_infer_result)stop("VM inference callback");
    vm_infer_result=status+1;
}
static void vm_inference(void){
    static int8_t weights[33*5],last[33];
    static uint8_t input[5*5],output[5];
    for(unsigned i=0;i<sizeof weights;i++)weights[i]=1;
    for(unsigned i=0;i<33;i++)last[i]=1;
    for(unsigned i=0;i<sizeof input;i++)input[i]=10+i/5;
    NativeDense model[]={{5,33,weights,NULL,9,0,0},{33,1,last,NULL,0,0,2}};
    NativeInference *p=native_infer_prepare(model,2,5,14,0);
    if(!p)stop("VM inference prepare");
    for(unsigned run=0;run<3;run++){
        vm_infer_result=0;
        if(native_infer_submit(p,input,sizeof input,output,sizeof output,vm_inferred,&vm_infer_result))
            stop("VM inference submit");
        if(run==1)native_infer_cancel(p);
        uint64_t end=ticks()+hz;
        while(!vm_infer_result){
            if(!tick_before(ticks(),end))stop("VM inference timeout");
            engine_dispatch();
            if(!vm_infer_result)engine_wait(end,0);
        }
        if(vm_infer_result!=1+(run==1?INFER_CANCELLED:INFER_OK))stop("VM inference status");
        if(run!=1)for(unsigned i=0;i<5;i++)
            if(output[i]!=(165*(i+1)+2)/4)stop("VM inference output");
    }
    if(native_infer_release(p))stop("VM inference release");
#ifdef NATIVE_INT8
    uint8_t report[64];
    if(lab_board(98,report,sizeof report)<=0)stop("VM inference report");
    uint64_t until=ticks()+15*hz;
    while(infer_test.model){
        if(!tick_before(ticks(),until))stop("VM inference report timeout");
        engine_dispatch();
        if(infer_test.model)engine_wait(until,0);
    }
    if(infer_test.status||infer_test.run!=INFER_WARM+INFER_RUNS)stop("VM inference report output");
    if(!infer_test.peak.sample||lab_board(101,report,sizeof report)<=0)stop("VM inference trace");
    for(unsigned i=0;i<3;i++)
        if(infer_test.peak.end[i]<=infer_test.peak.start[i])stop("VM inference worker interval");
#endif
}
