// Deliberately unblocked 64-bit oracle. Never uses packed weights or the
// engine's address, clipping, rounding or shape calculations.
static NativeShape spatial_reference(const NativeLayer *l,NativeShape s,
                                     const uint8_t *input,uint8_t *out){
    unsigned op=l->op;
    NativeShape d={(s.width+l->left+l->right-l->width)/l->stride_x+1,
                   (s.height+l->top+l->bottom-l->height)/l->stride_y+1,
                   op==INFER_CONV?l->outputs:s.channels,
                   op<=INFER_DEPTHWISE?l->output_zero:s.zero};
    for(unsigned y=0;y<d.height;y++)for(unsigned x=0;x<d.width;x++)
    for(unsigned c=0;c<d.channels;c++){
        int64_t sum=l->bias?l->bias[c]:0;
        unsigned count=0;
        for(int j=0;j<l->height;j++)for(int i=0;i<l->width;i++){
            int yy=(int)y*l->stride_y+j-l->top,xx=(int)x*l->stride_x+i-l->left;
            if(yy<0||xx<0||yy>=(int)s.height||xx>=(int)s.width)continue;
            const uint8_t *v=input+(yy*s.width+xx)*s.channels;
            unsigned index=(c*l->height+j)*l->width+i;
            if(op==INFER_CONV){
                for(unsigned k=0;k<s.channels;k++)
                    sum+=(v[k]-s.zero)*l->weights[index*s.channels+k];
            }else if(op==INFER_DEPTHWISE)sum+=(v[c]-s.zero)*l->weights[index];
            else if(op==INFER_MAX_POOL){if(v[c]>sum)sum=v[c];}
            else sum+=v[c];
            count++;
        }
        assert(count);
        if(op==INFER_AVG_POOL)sum=(sum+count/2)/count;
        if(op<=INFER_DEPTHWISE){
            if(l->shift)sum=(sum+(1ll<<(l->shift-1)))>>l->shift;
            sum+=l->output_zero;
        }
        *out++=sum<0?0:sum>255?255:sum;
    }
    return d;
}
static void spatial_case(NativeShape s,NativeLayer l,int unsafe){
    unsigned in=s.width*s.height*s.channels;
    unsigned c=l.op==INFER_CONV?l.outputs:s.channels;
    unsigned n=l.width*l.height*c*(l.op==INFER_CONV?s.channels:1);
    unsigned bytes=(s.width+l.left+l.right)*(s.height+l.top+l.bottom)*c;
    uint8_t *a=malloc(in),*ref=malloc(bytes);
    int8_t *weights=malloc(n);
    int32_t *bias=malloc(c*sizeof *bias);
    for(unsigned j=0;j<in;j++)a[j]=(j*137+j/7+47)&255;
    for(unsigned j=0;j<c;j++)bias[j]=(int)j*103-1011;
    for(unsigned j=0;j<n;j++)weights[j]=(int)((j*97+j/3)%129)-64;
    if(unsafe&&n>1)weights[0]=weights[1]=-128;
    if(l.op<=INFER_DEPTHWISE){l.weights=weights;l.bias=bias;}
    NativeShape expected=spatial_reference(&l,s,a,ref);
    unsigned len=expected.height*expected.width*expected.channels;
    uint8_t *dst=malloc(len);
    for(unsigned mode=0;mode<3;mode++){
        NativeShape out={0};
        NativeInference *p=native_infer_prepare_2d(&l,1,s,&out,mode==2?14:0,!mode);
        assert(p&&allocations==1&&out.width==expected.width&&out.height==expected.height&&
               out.channels==expected.channels&&out.zero==expected.zero);
        if(l.op==INFER_CONV&&unsafe)assert(p->layers->kernel==infer_scalar);
        assert(native_infer_submit(p,a,in-1,dst,len,done,&received)==INFER_INVALID);
        assert(native_infer_submit(p,a,in,dst,len-1,done,&received)==INFER_INVALID);
        memset(dst,0xab,len);
        assert(!native_infer_submit(p,a,in,dst,len,done,&received));
        drain(INFER_OK);
        assert(!memcmp(dst,ref,len));
        assert(!native_infer_release(p)&&!allocations);
    }
    free(dst);free(a);free(ref);free(weights);free(bias);
}
static void spatial_chain(void){
    uint8_t input[8*6*3],a[8*6*33],b[8*6*33],out[8*6*33];
    int8_t kernel[33*3*3*3],depth[33*3*3];
    for(unsigned i=0;i<sizeof input;i++)input[i]=i*17;
    for(unsigned i=0;i<sizeof kernel;i++)kernel[i]=(int)(i%13)-6;
    for(unsigned i=0;i<sizeof depth;i++)depth[i]=(int)(i%9)-4;
    NativeLayer layers[]={
        {.op=INFER_CONV,.width=3,.height=3,.stride_x=1,.stride_y=1,
         .weights=kernel,.outputs=33,.shift=5,.output_zero=113,.left=1,.top=1,.right=1,.bottom=1},
        {.op=INFER_AVG_POOL,.width=2,.height=2,.stride_x=2,.stride_y=2},
        {.op=INFER_DEPTHWISE,.width=3,.height=3,.stride_x=1,.stride_y=1,
         .weights=depth,.shift=2,.output_zero=125,.top=1,.bottom=1,.left=1,.right=1},
        {.op=INFER_MAX_POOL,.width=2,.height=2,.stride_x=1,.stride_y=1}
    };
    NativeShape in={8,6,3,91},d;
    NativeInference *p=native_infer_prepare_2d(layers,4,in,&d,14,0);
    assert(p&&d.width==3&&d.height==2&&d.channels==33&&d.zero==125);
    assert(!native_infer_submit(p,input,sizeof input,out,sizeof out,done,&received));
    worker_step((uint8_t *)pages[0]);
    native_infer_cancel(p);
    drain(INFER_CANCELLED);
    for(int trial=0;trial<2;trial++){
        for(unsigned i=0;i<sizeof input;i++)input[i]^=0x79;
        NativeShape t=spatial_reference(layers,in,input,a);
        t=spatial_reference(layers+1,t,a,b);
        t=spatial_reference(layers+2,t,b,a);
        spatial_reference(layers+3,t,a,b);
        if(trial){memset(kernel,0,sizeof kernel);memset(depth,0,sizeof depth);}
        assert(!native_infer_submit(p,input,sizeof input,out,sizeof out,done,&received));
        drain(INFER_OK);
        assert(!memcmp(out,b,3*2*33)&&allocations==1);
    }
    assert(!native_infer_release(p)&&!allocations);
}
static void spatial_tests(void){
    unsigned widths[]={1,3,15,16,17,32,35};
    for(unsigned op=INFER_CONV;op<=INFER_AVG_POOL;op++){
        for(unsigned i=0;i<7;i++)for(unsigned k=1;k<=4;k++){
            NativeLayer l={.op=op,.width=k,.height=5-k,.stride_x=1+i%2,.stride_y=1+k%2,
                .left=k-1,.right=k/2,.top=(5-k)/2,.bottom=4-k};
            if(op==INFER_CONV)l.outputs=widths[6-i];
            if(op<=INFER_DEPTHWISE){l.output_zero=133;l.shift=9;}
            spatial_case((NativeShape){7,6,widths[i],i%2?255:0},l,op==INFER_DEPTHWISE);
        }
        NativeLayer wide={.op=op,.width=41,.height=27,.stride_x=1,.stride_y=1,.left=2,.bottom=1};
        if(op==INFER_CONV)wide.outputs=17;
        if(op<=INFER_DEPTHWISE){wide.output_zero=99;wide.shift=14;}
        spatial_case((NativeShape){40,27,17,145},wide,0);
    }
    NativeLayer l={.op=INFER_CONV,.width=3,.height=3,.stride_x=1,.stride_y=1,
                   .outputs=33,.output_zero=128,.shift=10};
    NativeLayer mono={.op=INFER_CONV,.width=5,.height=5,.stride_x=2,.stride_y=1,
                      .outputs=32,.output_zero=128,.shift=9};
    spatial_case((NativeShape){19,9,1,125},mono,0);
    spatial_case((NativeShape){19,9,1,125},mono,1);
    mono.outputs=16;
    spatial_case((NativeShape){11,5,1,125},mono,0); // one full four-window group
    spatial_case((NativeShape){13,5,1,125},mono,0); // last window needs the general path
    mono=(NativeLayer){.op=INFER_AVG_POOL,.width=5,.height=5,.stride_x=5,.stride_y=5};
    spatial_case((NativeShape){175,10,1,0},mono,0);
    spatial_case((NativeShape){5,4,117,121},l,1);
    spatial_case((NativeShape){5,4,117,121},l,0);
    for(unsigned i=0;i<8;i++){
        NativeLayer quad=l;
        quad.stride_x=quad.stride_y=1+i/4;
        quad.outputs=i%2?32:16;
        NativeShape input={3+(4+i%4)*quad.stride_x,9,i<4?16:32,128};
        spatial_case(input,quad,0);
        spatial_case(input,quad,1);
        spatial_case((NativeShape){3+i%4,3,4*(i+1),128},quad,0);
    }
    l.width=l.height=1;l.outputs=16;
    spatial_case((NativeShape){4,5,32,127},l,0);
    NativeShape output={0},s={2,3,1,0};
    int8_t w=1;
    int32_t bias=INT32_MAX;
    l.weights=&w;l.outputs=1;l.bias=&bias;
    assert(!native_infer_prepare_2d(&l,1,s,&output,0,0)&&!allocations);
    l.op=INFER_DEPTHWISE;l.outputs=0;
    assert(!native_infer_prepare_2d(&l,1,s,&output,0,0)&&!allocations);
    l=(NativeLayer){.op=INFER_AVG_POOL,.width=2,.height=2,.stride_x=1,.stride_y=1};
    NativeShape huge={UINT32_MAX,2,1,0};
    assert(!native_infer_prepare_2d(&l,1,huge,&output,0,0));
    l.left=2;
    assert(!native_infer_prepare_2d(&l,1,s,&output,0,0));
    l.left=0;l.stride_y=0;
    assert(!native_infer_prepare_2d(&l,1,s,&output,0,0));
    l.stride_y=1;l.op=99;
    assert(!native_infer_prepare_2d(&l,1,s,&output,0,0)&&!output.width&&!allocations);
    puts("PASS spatial cases, asymmetric padding, partial tiles and invalid geometry");
}
