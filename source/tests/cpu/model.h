#include "model_fixture.h"
// One through six identity projections exercise both output banks and
// overlapping lifetimes, including input that spans multiple pages.
static void model_buffers(unsigned mask){
    enum { PIXELS=127*11*4, RECORD=24+4*4 };
    uint8_t data[20+6*RECORD]={0};
    memcpy(data,model_example,20);
    data[8]=127;data[12]=11;data[16]=4;
    for(unsigned count=1;count<=6;count++){
        uint8_t *rec=data+20+(count-1)*RECORD;
        memcpy(rec,model_example+20,24);
        data[4]=count;rec[2]=10;rec[4]=4;
        for(unsigned j=0;j<4;j++)rec[24+j*5]=1;
        InferSource source={.data=data,.left=20+count*RECORD,.limit=65536,.buffered=1};
        NativeModelInfo info;
        NativeInference *p=infer_decode(source,&info,mask,0);
        assert(p&&allocations==1&&p->input_bytes==PIXELS&&p->output_bytes==PIXELS);
        uint8_t *in=p->scratch[1],*out=p->out;
        assert(in+PIXELS<=out||out+PIXELS<=in);
        for(unsigned frame=0;frame<2;frame++){
            for(unsigned i=0;i<PIXELS;i++)in[i]=(uint8_t)(i+frame);
            assert(!native_infer_submit(p,in,PIXELS,out,PIXELS,done,&received));
            drain(INFER_OK);
            for(unsigned i=0;i<PIXELS;i++)assert(out[i]==(uint8_t)(i+frame));
        }
        memset(in,0,PIXELS);
        assert(native_infer_submit(p,in,PIXELS-1,out,PIXELS,done,&received)==INFER_INVALID);
        for(unsigned i=0;i<PIXELS;i++)assert(out[i]==(uint8_t)(i+1));
        assert(!native_infer_release(p)&&!allocations);
    }
}
// Odd-width columns cross both a 32 KiB packing turn and a 1024-byte tile.
static unsigned pack_turns;
static void pack_turn(void){pack_turns++;}
static void model_packing(void){
    enum { K=1027, C=65 };
    static uint8_t data[44+K*C],input[K],expected[C];
    memcpy(data,model_example,44);
    data[4]=data[8]=data[12]=1;
    data[16]=3;data[17]=4;data[21]=11;data[22]=128;data[24]=C;
    for(unsigned i=0;i<K;i++)input[i]=(i*31)&255;
    for(unsigned j=0;j<C;j++){
        int sum=0;
        for(unsigned i=0;i<K;i++){
            int value=(int)((i*19+j*3)%97)-48;
            data[44+j*K+i]=(uint8_t)value;
            sum+=value*(input[i]-10);
        }
        expected[j]=128+((sum+1024)>>11);
    }
    NativeModelInfo info;
    InferSource src={.data=data,.left=sizeof data,.limit=131072,.turn=pack_turn,.buffered=1};
    NativeInference *p=infer_decode(src,&info,0,0);
    assert(p&&pack_turns==2);
    memcpy(p->scratch[1],input,K);
    assert(!native_infer_submit(p,p->scratch[1],K,p->out,C,done,&received));
    drain(INFER_OK);
    assert(!memcmp(expected,p->out,C));
    assert(!native_infer_release(p)&&!allocations);
}
static void model_boxes(void){
    uint8_t data[44+5*5*5]={
        'N','I','M','1',1,0,128,1, 9,0,0,0, 7,0,0,0, 1,0,0,0,
        1,0,128,0, 5,0,0,0, 5,0,5,0,2,0,2,0, 0,0,0,0,0,0,0,0
    };
    NativeModelInfo info;
    NativeBox box;
    uint8_t grid[30]={0};
    NativeInference *p=native_infer_decode(data,sizeof data,&info,0,0);
    assert(p&&p->output_bytes==sizeof grid);
    grid[1]=255; // Geometry bytes cannot win the score comparison.
    grid[20]=grid[25]=200;grid[21]=134;grid[22]=126;grid[23]=4;grid[24]=2;
    assert(native_infer_peak(p,&info,grid,29,&box)==INFER_INVALID);
    assert(!native_infer_peak(p,&info,grid,30,&box)&&box.score==200&&
           box.x==4&&box.y==3&&box.width==4&&box.height==2);
    grid[0]=230;grid[1]=grid[2]=128;grid[3]=grid[4]=255;
    assert(!native_infer_peak(p,&info,grid,30,&box)&&!box.x&&!box.y&&box.width==9&&box.height==7);
    grid[1]=255;grid[2]=grid[3]=grid[4]=0;
    assert(!native_infer_peak(p,&info,grid,30,&box)&&box.x==8&&!box.y&&box.width==1&&box.height==1);
    assert(!native_infer_release(p));
    data[7]=0;
    p=native_infer_decode(data,sizeof data,&info,0,0);
    assert(p&&native_infer_peak(p,&info,grid,30,&box)==INFER_INVALID);
    assert(!native_infer_release(p));
    data[7]=2;
    assert(!native_infer_decode(data,sizeof data,&info,0,0));
    data[7]=1;data[22]=0;
    assert(!native_infer_decode(data,sizeof data,&info,0,0));
    data[22]=128;data[36]=1;
    assert(!native_infer_decode(data,sizeof data,&info,0,0)&&!allocations);
}
static void model_tests(void){
    model_boxes();
    enum { N=sizeof model_example };
    uint8_t storage[N+2],*data=storage+1;
    NativeModelInfo info={.layers=17};
    memcpy(data,model_example,N);data[N]=0;
    for(unsigned n=0;n<N;n++)assert(!native_infer_decode(data,n,&info,0,0));
    assert(!native_infer_decode(data,N+1,&info,0,0));
    assert(!native_infer_decode(NULL,N,&info,0,0));
    assert(!native_infer_decode(data,N,NULL,0,0));
    assert(!native_infer_decode(data,N,&info,1,0));
    assert(!infer_decode((InferSource){.data=data,.left=N,.limit=N},&info,0,0));
    const uint8_t invalid[][2]={{0,0},{4,0},{4,2},{7,1},{8,0},{20,5},{21,32},{23,2},
        {24,0},{28,0},{32,0},{36,1},{46,1},{47,1},{48,1},{49,1},{72,0}};
    for(unsigned i=0;i<sizeof invalid/sizeof *invalid;i++){
        data[invalid[i][0]]=invalid[i][1];
        assert(!native_infer_decode(data,N,&info,0,0));
        memcpy(data,model_example,N);
    }
    memset(data+8,255,4);
    assert(!native_infer_decode(data,N,&info,0,0));
    memcpy(data,model_example,N);
    memset(data+73,255,4);
    assert(!native_infer_decode(data,N,&info,0,0));
    memcpy(data,model_example,N);
    memset(data+93,255,3);data[96]=127;
    assert(!native_infer_decode(data,N,&info,0,0));
    assert(!allocations&&info.layers==17);
    unsigned masks[]={0
#ifdef INFER_X64
        ,14
#endif
    };
    for(unsigned m=0;m<sizeof masks/sizeof *masks;m++)for(unsigned depth=0;depth<2;depth++){
        memcpy(data,model_example,N);
        if(depth){data[20]=INFER_DEPTHWISE;data[24]=0;data[45]=INFER_MAX_POOL;}
        NativeInference *p=native_infer_decode(data,N,&info,masks[m],0);
        assert(p&&allocations==1&&info.layers==3&&info.input.width==2&&info.input.height==2);
        assert(info.input.zero==10&&info.output.channels==2&&info.output.zero==100);
        memset(data,0,N);
        uint8_t in[]={11,12,13,14},out[2];
        assert(!native_infer_submit(p,in,4,out,2,done,&received));
        native_infer_cancel(p);
        drain(INFER_CANCELLED);
        assert(!native_infer_submit(p,in,4,out,2,done,&received));
        drain(INFER_OK);
        assert(out[0]==(depth?125:116)&&out[1]==(depth?90:93));
        memset(in,10,4);
        assert(!native_infer_submit(p,in,4,out,2,done,&received));
        drain(INFER_OK);
        assert(out[0]==101&&out[1]==98&&allocations==1);
        assert(!native_infer_release(p)&&!allocations);
    }
    for(unsigned i=0;i<sizeof masks/sizeof *masks;i++)model_buffers(masks[i]);
    model_packing();
    puts("PASS NIM1 shapes, records, bias, rejection, cancellation and buffer reuse");
}
