// Submit only to explicitly selected application processors. The foreground
// never executes an INT8 kernel or waits synchronously for a worker.
#include "core/cpu/int8.h"
static I8Run int8_workers[3];
static unsigned int8_mask,int8_kind;
static NativeTimer int8_cleanup;
static int int8_idle(unsigned mask){
    for(unsigned i=0;i<3;i++)if(mask&(1u<<i)){
        Worker w;
        if(!worker_snapshot(i+1,&w)||w.active||w.ack!=speed_pages[i][JOB_REQUEST/4])return 0;
    }
    return 1;
}
static void int8_release(void){
    for(unsigned i=0;i<3;i++){
        I8Run *s=&int8_workers[i];
        if(s->data){pages_put((UINTN)s->data);s->data=NULL;}
    }
}
static void int8_retire(NativeTimer *t,uint64_t late){
    (void)late;
    if(int8_idle(int8_mask))int8_release();
    else timer_after_ms(100,t);
}
static void int8_status(Report *r,unsigned only){
    SAY("INT8 | Hz ");DEC(hz);SAY(" | mask ");DEC(int8_mask);ENDL();
    if(!int8_mask)return;
    for(unsigned i=0;i<3;i++)if((int8_mask&(1u<<i))&&(!only||only==i+1)){
        I8Run *s=&int8_workers[i];
        unsigned count=i8_windows(s->mode);
        if(s->mode==I8_POST)continue;
        SAY("AP ");DEC(i+1);SAY(" | errors ");DEC(s->errors);
        SAY(" | completed ");DEC(s->phase);SAY("/");DEC(count);ENDL();
        if(s->phase!=count||s->errors)continue;
        SAY("id phase start end APERF MACs thermal");ENDL();
        for(unsigned j=0;j<count;j++){
            I8Sample *v=&s->result[j];
            DEC(i+1);SAY(" ");DEC(j);SAY(" ");DEC(v->begin);SAY(" ");DEC(v->end);
            SAY(" ");DEC(v->cycles);SAY(" ");DEC(v->macs);SAY(" ");HEX(v->thermal,8);ENDL();
        }
    }
}
static int int8_report(Report *r,unsigned code){
    static const unsigned masks[]={1,2,4,3,7,7,7};
    unsigned mask=code>=84&&code<=90?masks[code-84]:0;
    unsigned kind=code==90?I8_POST:code==89?I8_SOAK:I8_RUN;
    if(code>=94){
        mask=code==95?1:7;
        kind=code==96?I8_S8_LONG:code==97?I8_U8_LONG:I8_COMPARE;
    }
    if(!int8_idle(int8_mask|mask)){SAY("INT8 busy or worker unavailable");ENDL();return r->n;}
    timer_cancel(&int8_cleanup);
    int8_release();
    if(!mask){
        if(code==83&&(int8_kind==I8_SOAK||int8_kind==I8_S8_LONG||int8_kind==I8_U8_LONG)){
            SAY("INT8 stopped | read int8 log 1, 2 or 3");ENDL();
        }
        else int8_status(r,code==83?0:code-90);
        return r->n;
    }
    for(unsigned i=0;i<3;i++)if(mask&(1u<<i)){
        const Simd *simd=(const Simd *)((const UINT8 *)speed_pages[i]+JOB_SIMD);
        if(!(simd->verified&SIMD_AVX2)){SAY("INT8 needs AVX2");ENDL();return -(int)r->n;}
    }
    if(kind==I8_POST&&int8_kind==I8_POST){
        SAY("Dispatch ");DEC(hz);
        for(unsigned i=0;i<3;i++){
            I8Run *s=&int8_workers[i];
            SAY(" ");DEC(s->entered-s->posted);
        }
        ENDL();
    }
    unsigned bytes=kind==I8_RUN?I8_BYTES:kind==I8_SOAK?sizeof(I8Matrix):sizeof(I8Pair);
    unsigned pages=(bytes+4095)/4096;
    int8_mask=int8_kind=0;
    for(unsigned i=0;i<3;i++)if(mask&(1u<<i)){
        I8Run *s=&int8_workers[i];
        *s=(I8Run){.seed=1111+i,.mode=kind,.hz=hz,
            .msr=monitor_cpu.supported&&(monitor_cpu.power.c&1)&&(monitor_cpu.power.a&1)};
        if(kind!=I8_POST){
            s->data=(int8_t *)(UINTN)pages_get(pages,0);
            if(!s->data){int8_release();SAY("INT8 allocation failed");ENDL();return -(int)r->n;}
        }
        *(I8Run **)((UINT8 *)speed_pages[i]+AP_INT8)=s;
    }
    int8_kind=kind;int8_mask=mask;
    UINT64 start=ordered_time()+hz;
    if(kind!=I8_POST){
        int8_cleanup.fire=int8_retire;
        if(!timer_at_ticks(start+hz*i8_windows(kind)+hz/10,&int8_cleanup)){
            int8_release();int8_mask=0;SAY("INT8 timer unavailable");ENDL();return -(int)r->n;
        }
        latency_geometry(r);
    }
    UINT64 posted=ordered_time();
    for(unsigned i=0;i<3;i++)if(mask&(1u<<i)){
        volatile UINT32 *p=speed_pages[i];
        int8_workers[i].start=start;
        int8_workers[i].posted=posted;
        worker_publish(p,JOB_REQUEST,((p[JOB_REQUEST/4]+256)&~255u)|JOB_INT8);
    }
    if(!r->n||kind!=I8_POST){SAY("INT8 started | mask ");DEC(mask);ENDL();}
    return r->n;
}
