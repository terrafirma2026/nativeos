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
    puts("PASS fused crop, resize, RGB/BGR, NV12 601/709, luma, odd edges and cancellation");
}
