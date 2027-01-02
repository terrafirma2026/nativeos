#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define WORKER_TEST
#define INFER_X64
static uint64_t ordered_time(void){static uint64_t time;return ++time;}
#include "core/cpu/worker.c"

static _Alignas(4096) uint32_t pages[3][1024];
static volatile uint32_t *speed_pages[]={pages[0],pages[1],pages[2]};
static Simd boot_simd;
static unsigned online=14,allocations;
static int worker_online(unsigned k){return k<4&&(online&(1u<<k));}
static int worker_snapshot(unsigned k,Worker *w){
    if(!worker_online(k))return 0;
    *w=*(Worker *)(pages[k-1]+JOB_REPLY/4);
    return 1;
}
static void worker_publish(volatile uint32_t *page,unsigned offset,uint32_t value){
    __atomic_store_n(page+offset/4,value,__ATOMIC_RELEASE);
}
void *native_pages(unsigned n){allocations++;return aligned_alloc(4096,n*4096u);}
void native_release(void *p){allocations--;free(p);}
#include "inference/engine.h"

static int received;
static void done(void *ctx,int status){
    assert(ctx==&received&&!received&&!infer_active);
    received=status+1;
}
static void drain(int status){
    for(int turn=0;turn<10000&&!received;turn++){
        // Skew worker progress and vary which core retires last.
        for(unsigned j=0;j<3;j++)if(turn%(j+1)==0)worker_step((uint8_t *)pages[j]);
        if(infer_ready())infer_turn();
    }
    assert(received==status+1&&!infer_ready());
    received=0;
}
#include "spatial.h"
#include "model.h"
#include "image.h"
static int32_t dot(const uint8_t *x,const NativeDense *d,unsigned j){
    int64_t v=d->bias?d->bias[j]:0;
    for(unsigned k=0;k<d->inputs;k++)v+=(x[k]-d->input_zero)*d->weights[j*d->inputs+k];
    assert(v>=INT32_MIN&&v<=INT32_MAX);
    return v;
}
static uint8_t reference(const uint8_t *x,const NativeDense *d,unsigned j){
    int64_t v=dot(x,d,j);
    if(d->shift)v=(v+(1ll<<(d->shift-1)))>>d->shift;
    v+=d->output_zero;
    return v<0?0:v>255?255:(uint8_t)v;
}
static void compare_rows(unsigned k,unsigned n,unsigned shift,int unsafe,unsigned rows){
    uint8_t *a=malloc(k*rows),*out=malloc(n*rows);
    int8_t *w=malloc(k*n);
    int32_t *bias=malloc(n*sizeof *bias);
    for(unsigned i=0;i<k*rows;i++)a[i]=(i*89+255)&255;
    for(unsigned i=0;i<k*n;i++)w[i]=(int)((i*87+15)%129)-64;
    for(unsigned i=0;i<n;i++)bias[i]=(int)i*11-63;
    if(unsafe)w[0]=w[1]=-128;
    NativeDense d={k,n,w,bias,119,121,shift};
    for(unsigned mode=0;mode<3;mode++){
        NativeInference *p=native_infer_prepare(&d,1,rows,mode==2?14:0,mode==0);
        assert(p&&allocations==1);
        assert(!((uintptr_t)p->layers->weights&63));
        assert(!((uintptr_t)p->layers->bias&63));
        assert((uint8_t *)p->layers->weights>=p->scratch[0]);
        int fast=mode&&!unsafe&&boot_simd.verified;
        assert(p->layers->kernel==(fast?infer_avx2:infer_scalar));
        if(fast&&mode==2&&rows==120&&n==96&&k==256)
            assert(p->layers->height==5&&p->layers->band_shift==3);
        for(unsigned j=0;j<n;j+=16){
            _Alignas(64) int32_t sums[16];
            memcpy(sums,p->layers->bias+j,sizeof sums);
            p->layers->kernel(p->layers,a,p->layers->weights+j*((k+3)&~3u),sums,k,NULL,0);
            for(unsigned i=0;i<16&&j+i<n;i++)assert(sums[i]==dot(a,&d,j+i));
        }
        memset(out,0xa5,n*rows);
        assert(native_infer_submit(p,a,k*rows,out,n*rows,done,&received)==INFER_OK);
        assert(!received&&native_infer_release(p)==INFER_BUSY);
        assert(native_infer_submit(p,a,k*rows,out,n*rows,done,&received)==INFER_BUSY);
        drain(INFER_OK);
        for(unsigned r=0;r<rows;r++)for(unsigned j=0;j<n;j++)
            assert(out[r*n+j]==reference(a+r*k,&d,j));
        assert(native_infer_release(p)==INFER_OK&&!allocations);
    }
    free(a);free(w);free(bias);free(out);
}
static void compare(unsigned k,unsigned n,unsigned shift,int unsafe){
    compare_rows(k,n,shift,unsafe,n%16==0?12:3);
}
static void boundaries(void){
    uint8_t input[64]={0},out[64*16];
    int8_t weights[16]={0};
    NativeDense d={1,16,weights,NULL,0,0,0};
    NativeInference *p=native_infer_prepare(&d,1,64,14,0);
    assert(p&&!native_infer_submit(p,input,sizeof input,out,sizeof out,done,&received));
    assert(p->lane[0].limit==22&&p->lane[1].tile==22&&
           p->lane[1].limit==43&&p->lane[2].tile==43&&p->lane[2].limit==64);
    uint8_t *page=(uint8_t *)pages[0];
    TimerQueue *q=&((WorkerPrivate *)(page+JOB_PRIVATE))->queue;
    NativeTimer t={0};
    assert(queue_set(q,0,1000000000,&t));
    assert(worker_step(page)&&p->lane[0].tile==1);
    assert(queue_cancel(q,&t));
    pages[0][AP_SPEED/4]++;
    assert(worker_step(page)&&p->lane[0].tile==2);
    pages[0][AP_SPEED/4]--;
    assert(worker_step(page)&&p->lane[0].tile>3);
    unsigned tile=p->lane[0].tile;
    native_infer_cancel(p);
    drain(INFER_CANCELLED);
    assert(p->lane[0].tile==tile);
    assert(!native_infer_release(p));
}
static void chain(void){
    int8_t w[]={1,0,0,1},v[]={1,-1};
    uint8_t a[]={0,1,9,2,255,0},out[3]={0};
    NativeDense layers[]={{2,2,w,NULL,0,0,0},{2,2,w,NULL,0,0,0},
                          {2,2,w,NULL,0,0,0},{2,1,v,NULL,0,2,1}};
    NativeInference *p=native_infer_prepare(layers,4,3,14,0);
    assert(p);
    memset(w,0,sizeof w);
    assert(native_infer_submit(p,a,5,out,3,done,&received)==INFER_INVALID);
    assert(native_infer_submit(p,a,6,a+1,3,done,&received)==INFER_INVALID);
    online=6;
    assert(native_infer_submit(p,a,6,out,3,done,&received)==INFER_BUSY);
    assert(!infer_active);
    online=14;
    assert(!native_infer_submit(p,a,6,out,3,done,&received));
    worker_step((uint8_t *)pages[0]);
    native_infer_cancel(p);
    assert(!infer_ready());
    drain(INFER_CANCELLED);
    assert(!native_infer_submit(p,a,6,out,3,done,&received));
    drain(INFER_OK);
    assert(out[0]==2&&out[1]==6&&out[2]==130);
    assert(!native_infer_release(p)&&!allocations);
    layers[1].input_zero=1;
    assert(!native_infer_prepare(layers,2,1,0,0));
    assert(!native_infer_prepare(layers,1,UINT32_MAX,0,0));
    assert(!native_infer_prepare(layers,1,1,1,0));
    int32_t bias=INT32_MAX;
    NativeDense bad={2,1,v,&bias,0,0,0};
    assert(!native_infer_prepare(&bad,1,1,0,0)&&!allocations);
}
int main(void){
    if(__builtin_cpu_supports("avx2"))boot_simd.verified=SIMD_AVX2;
    for(unsigned i=0;i<3;i++)*(Simd *)(pages[i]+JOB_SIMD/4)=boot_simd;
    unsigned widths[]={1,2,3,4,5,15,16,17,31,33,256,1023,1024,1025,2051};
    for(unsigned i=0;i<sizeof widths/sizeof *widths;i++)
        for(unsigned n=1;n<=35;n++)compare(widths[i],n,(i+n)%16,0);
    for(unsigned shift=0;shift<32;shift++){
        compare_rows(16,1,shift,0,128);
        compare(256,96,shift,0);
        compare_rows(256,96,shift,0,120);
    }
    compare_rows(128,64,9,0,48);
    compare_rows(256,80,9,0,60);
    compare_rows(252,80,0,0,25);
    compare_rows(4,16,31,0,20);
    compare_rows(16,1,5,1,128);
    compare(37,31,31,1);
    compare(1027,19,10,1);
    boundaries();
    model_tests();
    image_tests();
    spatial_tests();
    spatial_chain();
    // Recreate the three-worker dense plan after exercising larger windows.
    compare_rows(256,96,13,0,120);
    chain();
    boot_simd.verified=0;
    ((Simd *)(pages[1]+JOB_SIMD/4))->verified=0;
    compare(65,48,9,0); // One worker without AVX2 forces a shared scalar path.
    printf("PASS inference (%s), 630 cases, INT32 and U8, workers, cancellation and reuse\n",
           __builtin_cpu_supports("avx2")?"scalar + AVX2":"scalar");
}
