// A signed HDA output filter can change preview PCM, never touch the mixer,
// codec, DMA descriptors or pointers. Decode per output when installed.
// A preview owns four bytes of bytecode by value across all checkpoints.
#ifndef NATIVE_HDA_FILTER_H
#define NATIVE_HDA_FILTER_H
#include <stdint.h>
enum { HA_FILTER_BYTES=64, HA_FADE_IN=1, HA_FADE_OUT=2, HA_ATTENUATE=3 };
typedef struct { uint8_t in,out,gain,ops; } HaEnvelope;
typedef struct { HaEnvelope pin[2]; } HaFilter;
static HaFilter ha_filter;

static int ha_filter_decode(HaFilter *result,const uint8_t *p,unsigned n){
    static const uint8_t magic[8]={'N','H','A','F','0','1','\r','\n'};
    if(!p||n<12||n>HA_FILTER_BYTES||n%4)return 0;
    for(unsigned i=0;i<sizeof magic;i++)if(magic[i]!=p[i])return 0;
    HaFilter tmp={0};
    unsigned count[2]={0};
    for(unsigned i=8;i<n;i+=4){
        unsigned op=p[i],pins=p[i+1],arg=p[i+2];
        if(!pins||pins>3||p[i+3]||op<HA_FADE_IN||op>HA_ATTENUATE)return 0;
        if(op==HA_ATTENUATE?(!arg||arg>127):(arg<6||arg>12))return 0;
        for(unsigned j=0;j<2;j++)if(pins&(1u<<j)){
            HaEnvelope *e=tmp.pin+j;
            uint8_t *dst=op==HA_FADE_IN?&e->in:op==HA_FADE_OUT?&e->out:&e->gain;
            if(*dst)return 0;
            *dst=arg;
            // At most three distinct operations per pin. Preserve order:
            // fixed-point multiplication rounds after each instruction.
            e->ops|=op<<(2*count[j]++);
        }
    }
    if(result)*result=tmp;
    return 1;
}
static inline int ha_filter_enabled(HaEnvelope e){return e.ops!=0;}
static inline int ha_filter_loaded(void){
    return ha_filter_enabled(ha_filter.pin[0])||ha_filter_enabled(ha_filter.pin[1]);
}
// Dispatch once per instruction per slice. Only visit samples within the
// ramp. pcm_ping supplies dual mono, so one calculation serves both channels.
static inline void ha_filter_slice(HaEnvelope e,int16_t *dst,unsigned start,unsigned n,unsigned frames){
    for(unsigned ops=e.ops;ops;ops>>=2){
        unsigned op=ops&3,first=0,end=n;
        int scale,step,shift;
        if(op==HA_FADE_IN){
            unsigned rise=1u<<e.in;
            if(start>=rise)continue;
            if(end>rise-start)end=rise-start;
            scale=start;step=1;shift=e.in;
        }else if(op==HA_FADE_OUT){
            unsigned left=frames-start,fall=1u<<e.out;
            if(left>fall)first=left-fall;
            if(first>=end)continue;
            scale=left-1-first;step=-1;shift=e.out;
        }else{
            scale=e.gain;step=0;shift=7;
        }
        for(unsigned i=first;i<end;i++,scale+=step){
            int sample=(dst[2*i]*scale)>>shift;
            dst[2*i]=dst[2*i+1]=(int16_t)sample;
        }
    }
}
#endif
