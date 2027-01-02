// Dell debug builds only. Time the public submit-to-completion path,
// including worker interrupts, quantisation and the foreground callback.
#include "sdk/inference.h"
enum { INFER_WARM=8, INFER_RUNS=101 };
extern uint64_t peer_release_start,peer_clear_start,peer_clear_end;
typedef struct {
    uint64_t elapsed,start[3],end[3],release,clear,cleared;
    unsigned sample;
} InferTrace;
static struct {
    InferTrace peak,disconnect;
    NativeInference *model;
    uint8_t *input;
    uint64_t start,times[INFER_RUNS];
    unsigned run,scalar,status;
} infer_test;

// Relative TSC ticks. Copy only the peak and a submission overlapping
// peer cleanup. AP timestamps are visible after the last lane retires.
static void infer_record(unsigned sample,uint64_t elapsed){
    uint64_t t=infer_test.start;
    int closed=peer_release_start-t<elapsed;
    if(!closed&&elapsed<=infer_test.peak.elapsed)return;
    InferTrace v={.sample=sample,.elapsed=elapsed};
    for(unsigned i=0;i<3;i++){
        InferLane *lane=infer_test.model->lane+i;
        v.start[i]=lane->started-t;
        v.end[i]=lane->finished-t;
    }
    if(closed){
        v.release=peer_release_start-t;
        v.clear=peer_clear_start-t;
        v.cleared=peer_clear_end-t;
        infer_test.disconnect=v;
    }
    if(elapsed>infer_test.peak.elapsed)infer_test.peak=v;
}
static void infer_line(Report *r,const InferTrace *v){
    DEC(v->sample);SAY(" ");DEC(v->elapsed);
    for(unsigned i=0;i<3;i++){SAY(" ");DEC(v->start[i]);SAY(" ");DEC(v->end[i]);}
    SAY(" ");DEC(v->release);SAY(" ");DEC(v->clear);SAY(" ");DEC(v->cleared);ENDL();
}

static void infer_sample(void *context,int status){
    uint64_t elapsed=ordered_time()-infer_test.start;
    uint8_t *a=infer_test.input,*out=a+I8_M*I8_K;
    if(!status&&context){
        unsigned i=infer_test.run++;
        if(i>=INFER_WARM){
            infer_test.times[i-INFER_WARM]=elapsed;
            infer_record(i-INFER_WARM+1,elapsed);
        }
    }
    if(!status&&infer_test.run<INFER_WARM+INFER_RUNS){
        infer_test.start=ordered_time();
        status=native_infer_submit(infer_test.model,a,I8_M*I8_K,out,I8_M*I8_N,infer_sample,a);
        if(!status)return;
    }
    // Constant input per row and weight per column give an exact oracle.
    if(!status)for(int i=0;i<I8_M;i++)for(int j=0;j<I8_N;j++){
        int expected=128+(((i-60)*(j-48)+16)>>5);
        if(out[i*I8_N+j]!=expected)status=INFER_INVALID;
    }
    if(infer_test.model)native_infer_release(infer_test.model);
    native_release(a);
    infer_test.model=NULL;
    infer_test.status=status;
}
static int infer_report(Report *r,unsigned code){
    if(infer_test.model){SAY("Inference running");ENDL();return r->n;}
    if(code==101){
        SAY("TSC Hz ");DEC(hz);SAY(" | sample callback AP1-in out AP2-in out AP3-in out release clear-in out");ENDL();
        SAY("Peak ");infer_line(r,&infer_test.peak);
        SAY("SSH ");infer_line(r,&infer_test.disconnect);
        return r->n;
    }
    if(code==100){
        SAY("Inference ");SAY(infer_test.scalar?"scalar":"auto");
        SAY(" | Hz ");DEC(hz);SAY(" | status ");DEC(infer_test.status);
        SAY(" | completed ");DEC(infer_test.run);ENDL();
        if(infer_test.run==INFER_WARM+INFER_RUNS&&!infer_test.status){
            for(unsigned j=0;j<INFER_RUNS;j++){DEC(infer_test.times[j]);SAY(" ");}
            ENDL();
        }
        return r->n;
    }
    uint8_t *a=native_pages(((I8_M+I8_N)*I8_K+4095)/4096);
    if(!a){SAY("No inference memory");ENDL();return -(int)r->n;}
    int8_t *w=(int8_t *)(a+I8_M*I8_K);
    for(int i=0;i<I8_M;i++)__builtin_memset(a+i*I8_K,128+i-60,I8_K);
    for(int j=0;j<I8_N;j++)__builtin_memset(w+j*I8_K,j-48,I8_K);
    NativeDense d={I8_K,I8_N,w,NULL,128,128,13};
    infer_test.scalar=code==99;
    infer_test.peak=infer_test.disconnect=(InferTrace){0};
    infer_test.model=native_infer_prepare(&d,1,I8_M,14,infer_test.scalar);
    infer_test.input=a;infer_test.run=0;
    infer_sample(NULL,infer_test.model?INFER_OK:INFER_INVALID);
    SAY(infer_test.model?"Inference started":"Inference unavailable");ENDL();
    return r->n;
}
