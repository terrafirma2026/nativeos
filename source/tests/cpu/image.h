static void mapped_done(void *ctx,int status){
    assert(!ctx);
    done(&received,status);
}
static void pooled_image(NativeImage f,const uint8_t *src,unsigned mask,unsigned count){
    NativeLayer layers[]={
        {.op=INFER_AVG_POOL,.width=4,.height=4,.stride_x=4,.stride_y=4},
        {.op=INFER_MAX_POOL,.width=1,.height=1,.stride_x=1,.stride_y=1},
        {.op=INFER_MAX_POOL,.width=1,.height=1,.stride_x=1,.stride_y=1}
    };
    NativeModelInfo info={.input={132,12,1,13},.layers=count};
    InferSource source={.image=layers,.limit=UINT32_MAX,.buffered=1};
    NativeInference *m=infer_prepare(source,&info,mask,0);
    f.gain_q8=181;
    NativeInference *p=native_image_prepare(f,info.input,mask,0);
    uint8_t image[132*12],expect[33*3];
    assert(p&&m&&!native_infer_submit(p,src,p->input_bytes,image,sizeof image,done,&received));
    drain(INFER_OK);
    assert(!native_infer_submit(m,image,sizeof image,expect,sizeof expect,done,&received));
    drain(INFER_OK);
    image_bind(p,m);
    assert(p->output_bytes==(count==1?sizeof image:sizeof expect));
    assert(!native_infer_submit(p,src,p->input_bytes,p->out,p->output_bytes,done,&received));
    native_infer_cancel(p);
    drain(INFER_CANCELLED);
    assert(!native_infer_submit(p,src,p->input_bytes,p->out,p->output_bytes,done,&received));
    drain(INFER_OK);
    assert(!infer_mapped(m,p,mapped_done));
    drain(INFER_OK);
    assert(!memcmp(m->out,expect,sizeof expect));
    assert(!native_infer_release(p)&&!native_infer_release(m)&&!allocations);
}
static void image_tests(void){
    static uint8_t source[5*805],out[3*263*9+1];
    for(unsigned i=0;i<sizeof source;i++)source[i]=(i*23+i/41+73)&255;
    NativeImage f={.width=263,.height=5,.x=1,.y=1,.crop_width=262,.crop_height=4,
                    .pitch=805,.uv_offset=1340,.uv_pitch=267,.gain_q8=173};
    for(unsigned format=1;format<=4;format++){
        f.format=format;
        int nv=format>=3,hd=format==4;
        f.pitch=nv?267:805;
        unsigned n=nv?1340+2*267+264:4*805+263*3;
        for(unsigned c=1;c<=3;c+=2)for(unsigned w=261;w<=263;w++){
            NativeShape shape={w,9,c,31};
            unsigned bytes=w*9*c;
            for(unsigned mode=0;mode<=2;mode++){
#ifndef INFER_X64
                if(mode)break;
#endif
                NativeInference *p=native_image_prepare(f,shape,mode==2?14:0,!mode);
                assert(p&&p->input_bytes==n&&p->output_bytes==bytes);
                assert(native_infer_submit(p,source,n-1,out,bytes,done,&received)==INFER_INVALID);
                assert(!native_infer_submit(p,source,n,out,bytes,done,&received));
                native_infer_cancel(p);
                drain(INFER_CANCELLED);
                memset(out,238,bytes+1);
                assert(!native_infer_submit(p,source,n,out,bytes,done,&received));
                drain(INFER_OK);
                for(unsigned i=0;i<bytes;i++){
                    unsigned x=1+(2*(i/c%w)+1)*262/(2*w),y=1+(2*(i/c/w)+1)*4/18;
                    const uint8_t *s=source+f.pitch*y;
                    int v;
                    if(nv){
                        const uint8_t *uv=source+1340+y/2*267+2*(x/2);
                        int u=uv[0]-128,b=uv[1]-128;
                        int chroma[]={b*(hd?459:409),-u*(hd?55:100)-b*(hd?136:208),u*(hd?541:516)};
                        v=(298*(s[x]-16)+(c==1?0:chroma[i%3])+128)>>8;
                    }else{
                        s+=3*x;
                        int rgb[]={s[format==1?0:2],s[1],s[format==1?2:0]};
                        v=c==1?(77*rgb[0]+150*rgb[1]+29*rgb[2]+128)/256:rgb[i%3];
                    }
                    v=v<0?0:v>255?255:v;
                    v=(173*v+128)/256+31;
                    assert(out[i]==v);
                }
                assert(out[bytes]==238&&!native_infer_release(p)&&!allocations);
            }
        }
    }
    NativeShape shape={1,1,3,0};
    f.uv_offset=0;
    assert(!native_image_prepare(f,shape,0,0));
    f.uv_offset=UINT32_MAX;
    assert(!native_image_prepare(f,shape,0,0));
    f.format=INFER_RGB;f.pitch=789;f.x=2;
    assert(!native_image_prepare(f,shape,0,0));
    NativeLayer layers[]={
        {.op=INFER_AVG_POOL,.width=5,.height=5,.stride_x=5,.stride_y=5},
        {.op=INFER_MAX_POOL,.width=5,.height=5,.stride_x=1,.stride_y=1}
    };
    NativeModelInfo info={.input={40,30,1,0},.layers=2};
    NativeInference *p=native_infer_prepare_2d(layers,2,info.input,&info.output,0,0);
    NativeBox box;
    uint8_t scores[]={22,88,132,199,251,4,251,15};
    assert(p&&p->output_bytes==8);
    assert(native_infer_peak(p,&info,scores,7,&box)==INFER_INVALID);
    assert(!native_infer_peak(p,&info,scores,8,&box)&&box.score==251&&box.x==0&&
           box.y==5&&box.width==25&&box.height==25);
    assert(!native_infer_release(p));
    layers[1].op=INFER_CONV;
    layers[1].outputs=17;
    int8_t kernel[25*17];
    for(unsigned i=0;i<sizeof kernel;i++)kernel[i]=i%19-9;
    layers[1].weights=kernel;layers[1].shift=5;
    uint8_t grid[8*17],input[40*30];
    for(unsigned i=0;i<sizeof input;i++)input[i]=i%17;
    for(unsigned mode=0;mode<2;mode++){
        p=native_infer_prepare_2d(layers,2,info.input,&info.output,0,mode);
        assert(p&&!native_infer_submit(p,input,sizeof input,grid,sizeof grid,done,&received));
        drain(INFER_OK);
        for(unsigned i=0;i<sizeof grid;i++){
            int sum=16;
            for(unsigned j=0;j<25;j++){
                unsigned start=(i/17%4+j%5)*5+(i/68+j/5)*200,v=12;
                for(unsigned a=0;a<25;a++)v+=input[start+a/5*40+a%5];
                sum+=(int)(v/25)*kernel[i%17*25+j];
            }
            assert(grid[i]==(sum<0?0:sum>=8192?255:sum>>5));
        }
        assert(!native_infer_release(p));
    }
    static uint8_t tiled[24576],linear[192*70],actual[137*34*3],expect[sizeof actual];
    for(unsigned i=0;i<sizeof linear;i++){
        unsigned x=i%192,y=i/192;
        unsigned off=y<40?0:16384;
        if(off)y-=40;
        unsigned tile=(y/32)*2+x/128,chunk=((x%128)/16)*32+y%32;
        tiled[off+tile*4096+chunk*16+x%16]=linear[i]=(uint8_t)(i*17+i/27);
    }
    f=(NativeImage){192,40,3,3,189,37,192,7680,192,INFER_NV12_709,256};
    shape=(NativeShape){137,34,3,0};
    for(unsigned i=0;i<2;i++){
        if(i){f.pitch=f.uv_pitch=256;f.uv_offset=16384;f.format=INFER_NV12_Y_709;}
        for(unsigned n=1;n<=3;n++){
            pooled_image(f,i?tiled:linear,0,n);
#ifdef INFER_X64
            pooled_image(f,i?tiled:linear,14,n);
#endif
        }
        p=native_image_prepare(f,shape,0,0);
        assert(p&&!native_infer_submit(p,i?tiled:linear,i?sizeof tiled:sizeof linear,
                                      i?actual:expect,sizeof actual,done,&received));
        drain(INFER_OK);
        assert(!native_infer_release(p));
    }
    assert(!memcmp(actual,expect,sizeof actual));
    puts("PASS fused crop, resize, RGB/BGR, NV12 601/709, luma, odd edges and cancellation");
}
