// Active-low NEC pulse-distance codes. Keep the two address bytes as sent,
// so a normal address and an extended one share the same matching path.
#pragma once
enum { NEC_NONE,NEC_START,NEC_MARK,NEC_SPACE,NEC_END,NEC_HOLD };
enum { NEC_NEW=1u<<24, NEC_REPEAT=1u<<25 };
typedef struct {
    uint64_t edge,accepted;
    uint32_t unit,phase,bits,data,last;
} NecDecoder;
static int nec_edge(NecDecoder *d,uint64_t tick,int high){
    uint64_t dt=tick-d->edge;
    d->edge=tick;
    unsigned u=d->unit;
    if(high&&dt>=14*u&&dt<=18*u){
        d->phase=NEC_START;
        return 0;
    }
    unsigned phase=d->phase;
    d->phase=NEC_NONE;
    if(!high){
        if(phase==NEC_START){
            if(dt>=7*u&&dt<=9*u){
                d->phase=NEC_MARK;
                d->bits=d->data=d->last=0;
            }else if(dt>=3*u&&dt<=5*u)d->phase=NEC_HOLD;
        }else if(phase==NEC_SPACE){
            if(dt>=2*u&&dt<=4*u)d->data|=1u<<d->bits;
            else if(dt<u/2||dt>u+u/2)return 0;
            d->phase=++d->bits==32?NEC_END:NEC_MARK;
        }
        return 0;
    }
    if(dt<u/2||dt>u+u/2)return 0;
    if(phase==NEC_MARK)d->phase=NEC_SPACE;
    if(phase==NEC_END&&((d->data>>24)^((d->data>>16)&255))==255){
        d->last=(d->data&0xffffff)|NEC_NEW;
        d->accepted=tick;
        return d->last;
    }
    if(phase==NEC_HOLD&&d->last&&tick-d->accepted>=50*u&&tick-d->accepted<=260*u){
        d->accepted=tick;
        return d->last|NEC_REPEAT;
    }
    return 0;
}
