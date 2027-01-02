#pragma once
#include <stdint.h>
// NVF1: big-endian sequence, byte count and zero-based chunk number.
// Only one frame is assembled. A newer sequence retires an incomplete one.
enum { FRAME_CHUNK=1400, FRAME_LIMIT=16*1024*1024, FRAME_HEADER=16 };
typedef struct {
    uint8_t *data;
    unsigned capacity,exact;
    uint32_t sequence,size,remaining;
    unsigned complete,lost,duplicate,stale,bad,gaps;
    uint32_t bits[(FRAME_LIMIT/FRAME_CHUNK+32)/32];
} FrameRx;

static uint32_t frame_word(const uint8_t *p){
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|p[2]<<8|p[3];
}
// Return the exclusive end of an accepted fragment, zero for a drop.
static unsigned frame_receive(FrameRx *f,const uint8_t *p,unsigned n){
    if(n<=FRAME_HEADER||__builtin_memcmp(p,"NVF1",4))goto bad;
    uint32_t id=frame_word(p+4),bytes=frame_word(p+8),part=frame_word(p+12);
    if(!bytes||bytes>f->capacity||bytes>FRAME_LIMIT||(f->exact&&bytes!=f->exact)||
       part>(bytes-1)/FRAME_CHUNK)goto bad;
    unsigned offset=part*FRAME_CHUNK,len=bytes-offset;
    if(len>FRAME_CHUNK)len=FRAME_CHUNK;
    if(n!=len+FRAME_HEADER)goto bad;
    if(!f->size||id!=f->sequence){
        if(f->size){
            uint32_t delta=id-f->sequence;
            if(delta>=0x80000000u){f->stale++;return 0;}
            f->gaps+=delta-1;
            f->lost+=!!f->remaining;
        }
        f->sequence=id;f->size=f->remaining=bytes;
        __builtin_memset(f->bits,0,(1+((bytes-1)/FRAME_CHUNK)/32)*sizeof f->bits[0]);
    }
    if(bytes!=f->size)goto bad;
    uint32_t *word=f->bits+part/32,bit=1u<<(part%32);
    if(*word&bit){f->duplicate++;return 0;}
    *word|=bit;
    __builtin_memcpy(f->data+offset,p+FRAME_HEADER,len);
    f->remaining-=len;
    if(!f->remaining)f->complete++;
    return offset+len;
bad:
    f->bad++;
    return 0;
}
