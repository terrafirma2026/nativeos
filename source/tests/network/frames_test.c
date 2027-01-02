#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "network/frames.h"

static uint8_t packet[FRAME_HEADER+FRAME_CHUNK],out[FRAME_LIMIT+1];
static void word(uint8_t *p,unsigned v){
    p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
static int part(FrameRx *rx,unsigned seq,unsigned size,unsigned i){
    word(packet+4,seq);word(packet+8,size);word(packet+12,i);
    unsigned bytes=size-i*FRAME_CHUNK;
    if(bytes>FRAME_CHUNK)bytes=FRAME_CHUNK;
    memset(packet+16,(i+seq)&255,bytes);
    unsigned end=frame_receive(rx,packet,16+bytes);
    assert(!end||end==i*FRAME_CHUNK+bytes);
    return end&&!rx->remaining;
}
int main(void){
    FrameRx rx={.data=out,.capacity=FRAME_LIMIT};
    memcpy(packet,"NVF1",4);
    assert(!part(&rx,0xfffffffe,2801,1));
    assert(!part(&rx,0xffffffff,2801,2));
    assert(!part(&rx,0xffffffff,2801,2));
    assert(!part(&rx,0xffffffff,2801,1));
    assert(!part(&rx,0xfffffffe,2801,0));
    assert(!part(&rx,0xffffffff,2800,0));
    assert(part(&rx,0xffffffff,2801,0));
    assert(out[0]==255&&out[1400]==0&&out[2800]==1);
    assert(!part(&rx,0xffffffff,2801,0));
    assert(part(&rx,0,1,0));
    assert(rx.duplicate==2&&rx.lost==1&&rx.stale==1&&rx.bad==1&&rx.complete==2);
    rx.exact=FRAME_LIMIT;
    assert(!part(&rx,2,1400,0));
    assert(!part(&rx,2,FRAME_LIMIT+1,0));
    assert(!part(&rx,2,FRAME_LIMIT,UINT32_MAX));
    for(unsigned i=0;i<16;i++)assert(!frame_receive(&rx,packet,i));
    out[FRAME_LIMIT]=127;
    for(int j=(FRAME_LIMIT-1)/FRAME_CHUNK;j>=0;j--)
        assert(part(&rx,3,FRAME_LIMIT,j)==!j);
    assert(rx.gaps==2&&rx.complete==3&&out[FRAME_LIMIT]==127);
    for(unsigned j=0;j<FRAME_LIMIT;j++)assert(out[j]==(uint8_t)(3+j/FRAME_CHUNK));
    puts("PASS frame reordering, loss, duplicate, wrap, invalid lengths and 16 MiB boundary");
}
