#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/video/avc.h"
int main(void){
    // Header fields from a 640x640 baseline NVENC IDR. Macroblock data is
    // not part of the host parser test.
    uint8_t stream[]={0,0,0,1,0x67,0x42,0xc0,0x1f,0x95,0x90,0x0a,0x01,0x46,0xc0,
        0,0,1,0x68,0xcb,0x8f,0x20,0,0,1,0x65,0xb8,4,0x0c,0xf1,0x18,0xa0};
    AvcPicture p;
    assert(avc_picture(stream,sizeof stream,&p));
    assert(p.width==640&&p.height==640&&p.qp==14&&p.header_bits==36&&
           p.deblock==0&&p.offset==24&&p.length==7);
    for(unsigned n=0;n<29;n++)assert(!avc_picture(stream,n,&p));
    stream[24]=0x41;
    assert(!avc_picture(stream,sizeof stream,&p));
    stream[24]=0x65;
    stream[5]=100;
    assert(!avc_picture(stream,sizeof stream,&p));
    uint8_t escape[]={0,0,3,2,0};
    AvcBits bits={.p=escape,.length=5};
    assert(avc_bits(&bits,24)==2&&bits.pos==4&&!bits.failed);
    escape[3]=4;
    bits=(AvcBits){.p=escape,.length=5};
    avc_bits(&bits,24);
    assert(bits.failed);
    puts("PASS AVC IDR dimensions, QP, bit offset, truncation and escape handling");
}
