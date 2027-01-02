#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "drivers/video/avc.h"
int main(void){
    for(unsigned i=0;i<64;i++){
        uint8_t sample[68]={0};
        sample[i+2]=1;
        assert(avc_prefix(sample,i+2,0)==i+2);
        assert(avc_prefix(sample,sizeof sample,0)==i);
        assert(avc_prefix(sample,sizeof sample,i+1)==sizeof sample);
    }
    // Header fields from a 640x640 baseline NVENC IDR. Macroblock data is
    // not part of the host parser test.
    uint8_t stream[]={0,0,0,1,0x67,0x42,0xc0,0x1f,0x95,0x90,0x0a,0x01,0x46,0xc0,
        0,0,1,0x68,0xcb,0x8f,0x20,0,0,1,0x65,0xb8,4,0x0c,0xf1,0x18,0xa0};
    AvcPicture p;
    uint8_t hd[]={0,0,1,0x67,0x42,0xc0,0x2a,0x95,0x90,0x07,0x80,0x22,0x7e,0x5c,
        0,0,1,0x68,0xcb,0x8f,0x20,0,0,1,0x65,0xb8,4,0x0c,0xf2,0x72};
    assert(avc_picture(hd,sizeof hd,&p)&&p.width==1920&&p.height==1080);
    hd[13]=0x04; // bottom crop exceeds a macroblock
    assert(!avc_picture(hd,sizeof hd,&p));
    assert(avc_picture(stream,sizeof stream,&p));
    assert(p.width==640&&p.height==640&&p.qp==14&&p.header_bits==36&&
           p.deblock==0&&p.offset==24&&p.length==7);
    for(unsigned n=0;n<29;n++)assert(!avc_picture(stream,n,&p));
    uint8_t frame[64];
    memcpy(frame,stream,sizeof stream);
    memset(frame+sizeof stream,0x55,sizeof frame-sizeof stream);
    frame[63]=frame[62]=0;
    AvcScan scan={0};
    AvcPicture full;
    assert(avc_picture(frame,sizeof frame,&full));
    for(unsigned split=1;split<sizeof frame;split++){
        avc_fragment(&scan,frame,0,split);
        avc_fragment(&scan,frame,split,sizeof frame);
        assert(avc_finish(&scan,frame,sizeof frame,&p)&&!memcmp(&p,&full,sizeof p));
    }
    avc_fragment(&scan,frame,0,32);
    avc_fragment(&scan,frame,32,48);
    avc_fragment(&scan,frame,48,64);
    assert(scan.checked==64&&avc_finish(&scan,frame,64,&p)&&p.length==38);
    avc_fragment(&scan,frame,0,32);
    avc_fragment(&scan,frame,48,64);
    avc_fragment(&scan,frame,32,48);
    assert(scan.checked!=64&&avc_finish(&scan,frame,64,&p)&&!memcmp(&p,&full,sizeof p));
    frame[47]=0; // A fragment may end on a zero inside the slice.
    avc_fragment(&scan,frame,0,48);
    avc_fragment(&scan,frame,48,64);
    assert(scan.checked==64&&avc_finish(&scan,frame,64,&p)&&p.length==38);
    frame[45]=frame[46]=0;frame[47]=1;frame[48]=0x65;
    for(unsigned split=45;split<50;split++){
        avc_fragment(&scan,frame,0,split);
        avc_fragment(&scan,frame,split,64);
        assert(!avc_finish(&scan,frame,64,&p));
    }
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
