#include "tests/cpu/model_fixture.h"
// Exercise the real mailbox, completion IPI and foreground dispatcher.
static int vm_infer_result;
static void vm_inferred(void *ctx,int status){
    if(ctx!=&vm_infer_result||vm_infer_result)stop("VM inference callback");
    vm_infer_result=status+1;
}
static int vm_model(const char *command){
    uint8_t reply[320];
    return lab_model(command,reply,sizeof reply,1)>0;
}
static void vm_inference(void){
    if(!decoder_driver&&(!vm_model("media")||vm_model("media open")||
       vm_model("media decode /workspace/missing")||!vm_model("media close")||decoder_owner))
        stop("VM absent video decoder");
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
    // Three spatial stages and a pointwise projection. Each channel
    // contains a constant after the first convolution and zero adjustment.
    static int8_t kernel[32*4],depth[32*9],point[16*32];
    static uint8_t pixels[8*8],mapped[3*3*16];
    __builtin_memset(pixels,5,sizeof pixels);
    for(unsigned j=0;j<32;j++){
        kernel[j*4+j%4]=1+j;
        depth[j*9+4]=1;
        if(j<16)point[j*32+j]=1;
    }
    NativeLayer spatial[]={
        {.op=INFER_CONV,.width=2,.height=2,.stride_x=1,.stride_y=1,.outputs=32,.weights=kernel,.output_zero=7},
        {.op=INFER_DEPTHWISE,.width=3,.height=3,.stride_x=1,.stride_y=1,.weights=depth,
         .top=1,.bottom=1,.left=1,.right=1},
        {.op=INFER_MAX_POOL,.width=2,.height=2,.stride_x=2,.stride_y=2},
        {.op=INFER_AVG_POOL,.width=3,.height=3,.stride_x=1,.stride_y=1,.left=1,.right=1,.top=1,.bottom=1},
        {.op=INFER_CONV,.width=1,.height=1,.stride_x=1,.stride_y=1,.outputs=16,.weights=point}
    };
    NativeShape shape;
    p=native_infer_prepare_2d(spatial,5,(NativeShape){8,8,1,2},&shape,14,0);
    vm_infer_result=0;
    if(!p||shape.width!=3||shape.height!=3||shape.channels!=16||
       native_infer_submit(p,pixels,sizeof pixels,mapped,sizeof mapped,vm_inferred,&vm_infer_result))
        stop("VM spatial submission");
    uint64_t timeout=ticks()+hz;
    while(!vm_infer_result){
        if(!tick_before(ticks(),timeout))stop("VM spatial timeout");
        engine_dispatch();
        if(!vm_infer_result)engine_wait(timeout,0);
    }
    if(vm_infer_result!=1||native_infer_release(p))stop("VM spatial completion");
    for(unsigned j=0;j<sizeof mapped;j++)if(mapped[j]!=3*(1+j%16))stop("VM spatial output");
    static uint8_t frame[6][160],luma[4][160];
    for(unsigned y=0;y<4;y++)for(unsigned x=0;x<160;x++)frame[y][x]=(x+y)&1?16:235;
    NativeImage image={160,4,0,0,160,4,160,640,160,INFER_NV12_709,256};
    p=native_image_prepare(image,(NativeShape){160,4,1,0},14,0);
    vm_infer_result=0;
    if(!p||native_infer_submit(p,&frame[0][0],sizeof frame,&luma[0][0],sizeof luma,
                              vm_inferred,&vm_infer_result))stop("VM image submit");
    timeout=ticks()+hz;
    while(!vm_infer_result){
        if(!tick_before(ticks(),timeout))stop("VM image timeout");
        engine_dispatch();
        if(!vm_infer_result)engine_wait(timeout,0);
    }
    if(vm_infer_result!=1||native_infer_release(p))stop("VM image completion");
    for(unsigned y=0;y<4;y++)for(unsigned x=0;x<160;x++)
        if(luma[y][x]!=(((x+y)&1)?0:255))stop("VM image output");
    const char *path="/workspace/NimTest.nim";
    unsigned h,written;
    if(ws_open(path,42,&h)||ws_io(h,1,0,(uint8_t *)model_example,sizeof model_example,&written)||
       written!=sizeof model_example||ws_close(h))stop("VM model file");
    unsigned desktop_handle;
    if(ws_open("/efi/EFI/NVTest.txt",1,&desktop_handle)||!vm_model("load 14 /workspace/NimTest.nim")||
       vm_model("run /workspace/NimTest.nim")||ws_close(desktop_handle)||
       ws_change(13,path,NULL))stop("VM model load");
    uint8_t sample[]={11,12,13,14};
    if(ws_open(path,42,&h)||ws_io(h,1,0,sample,4,&written)||written!=4||ws_close(h)||
       vm_model("load /workspace/NimTest.nim")||!vm_model("run /workspace/NimTest.nim"))
        stop("VM model submit");
    timeout=ticks()+hz;
    while(infer_active){
        if(!tick_before(ticks(),timeout))stop("VM model timeout");
        engine_dispatch();
        if(infer_active)engine_wait(timeout,0);
    }
    if(model_state!=INFER_OK)stop("VM model completion");
    if(vm_model("frame rgb 2 2 /workspace/NimTest.nim"))stop("VM short frame accepted");
    if(vm_model("save /workspace/NimTest.nim"))stop("VM model overwrite");
    if(ws_change(13,path,NULL))stop("VM model remove input");
    if(ws_open("/efi/EFI/NVTest.txt",1,&desktop_handle)||!vm_model("save /workspace/NimTest.nim")||
       ws_close(desktop_handle)||!vm_model("close"))stop("VM model save");
    if(ws_open(path,1,&h)||ws_io(h,0,0,output,5,&written)||written!=2||ws_close(h))
        stop("VM model readback");
    if(output[0]!=116||output[1]!=93)stop("VM model output");
    if(ws_change(13,path,NULL))stop("VM model cleanup");
    if(ws_open(path,42,&h)||ws_io(h,1,0,(uint8_t *)model_example,sizeof model_example,&written)||
       written!=sizeof model_example||ws_close(h)||!vm_model("load 14 /workspace/NimTest.nim")||
       ws_change(13,path,NULL))stop("VM frame model");
    uint8_t rgb[]={1,1,1,11,11,11,12,12,12,2,2,2,13,13,13,14,14,14};
    if(ws_open(path,42,&h)||ws_io(h,1,0,rgb,sizeof rgb,&written)||written!=sizeof rgb||
       ws_close(h)||vm_model("frame rgb 3 2 crop 2 0 2 2 /workspace/NimTest.nim")||
       !vm_model("frame rgb 3 2 crop 1 0 2 2 /workspace/NimTest.nim"))stop("VM frame file");
    timeout=ticks()+hz;
    while(infer_active){
        if(!tick_before(ticks(),timeout))stop("VM frame timeout");
        engine_dispatch();
        if(infer_active)engine_wait(timeout,0);
    }
    if(model_state||!vision.completed||model_plan->out[0]!=116||model_plan->out[1]!=93||
       !vm_model("close")||ws_change(13,path,NULL))stop("VM frame result");
#ifdef NATIVE_INT8
    uint8_t report[64];
    for(unsigned code=98;code<=109;code++){
        if(code==100||code==101)continue;
        if(lab_board(code,report,sizeof report)<=0)stop("VM inference report");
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
    }
#endif
}
