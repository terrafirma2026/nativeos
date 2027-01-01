// One unsuspended compute stream on group 0. The MCU supplies all six
// interface offsets. Keep the control directory and DMA words disjoint.
#include "mali_firmware.h"
static int csf_queue_open(MaliFirmware *fw,uint64_t cores){
    volatile uint32_t *p=fw->shared;
    unsigned groups=p[4],stride=p[5];
    if(fw->size<0x104c||groups<3||groups>31||(stride&3)||stride<76||
       stride>(fw->size-4096)/groups)return 0;
    volatile uint32_t *g=p+1024;
    unsigned streams=g[5],step=g[6];
    if(!streams||streams>32||step<12||(step&3)||step>(stride-64)/streams)return 0;
    MaliQueue *q=&fw->queue;
    for(unsigned i=0;i<streams;i++){
        volatile uint32_t *s=g+16+i*(step/4);
        unsigned features=s[0],slots=(features>>8)&255;
        if(!(features&0x10000)||(features&255)<3||!slots||slots>16)continue;
        if(q->pixels&&((features&255)<39||slots<2))continue;
        unsigned off[]={0,4096,4*(fw->in-p),4*(fw->out-p),g[1]-CSF_SHARED,
                        g[2]-CSF_SHARED,s[1]-CSF_SHARED,s[2]-CSF_SHARED};
        unsigned len[]={32,groups*stride,32,28,88,32,96,192};
        for(unsigned j=2;j<8;j++){
            if((off[j]&3)||off[j]>fw->size-len[j])return 0;
            for(unsigned k=0;k<j;k++)
                if(off[j]<off[k]+len[k]&&off[k]<off[j]+len[j])return 0;
        }
        q->gi=p+off[4]/4;q->go=p+off[5]/4;q->si=p+off[6]/4;q->so=p+off[7]/4;
        if((q->gi[0]|q->go[0]|q->si[0]|q->so[0])&7)return 0;
        q->stream=i;q->slots=slots;
        fw->in[6]=cores;fw->in[7]=cores>>32;
        return 1;
    }
    return 0;
}
static void csf_group_notify(MaliFirmware *fw,uintptr_t b){
    fw->in[2]=(fw->in[2]&~1u)|(~fw->out[2]&1);
    csf_notify(b);
}
// A single producer and one outstanding batch. Offsets are monotonic,
// only accesses to the physical ring wrap at the page boundary.
static void csf_publish(MaliQueue *q,uint64_t *start,uint64_t *p){
    *p++=(1ull<<56)|CSF_FENCE;
    *p++=(1ull<<56)|(2ull<<48)|1;
    *p++=(3ull<<56)|(((1ull<<q->slots)-1)<<16);
    *p++=(51ull<<56)|(2ull<<32)|1;
    *p++=47ull<<56;
    while((p-start)&7)*p++=0;
    unsigned len=(p-start)*8,offset=q->bytes&4095;
    if(start!=q->ring){
        unsigned first=len<4096-offset?len:4096-offset;
        memcpy(q->ring+offset/8,start,first);
        if(first<len)memcpy(q->ring,start+first/8,len-first);
    }
    q->sequence++;
    q->insert[1]=q->bytes;
    q->bytes+=len;
    dma_release();
    *q->insert=q->bytes;
    dma_release();
}
static void csf_submit(MaliFirmware *fw,uintptr_t b){
    MaliQueue *q=&fw->queue;
    csf_publish(q,q->ring,q->pixels?valhall_dispatch(q->ring):q->ring);
    volatile uint32_t *s=q->si,*g=q->gi;
    s[1]=1u<<8;s[3]=~0u;
    s[4]=CSF_RING;s[5]=0;s[6]=4096;
    s[12]=CSF_IO;s[13]=0;s[14]=CSF_IO+4096;s[15]=0;
    s[0]=1|(1u<<8)|(1u<<10); // start, notify on sync wait or empty
    g[8]=fw->in[6];g[9]=fw->in[7];
    for(unsigned i=10;i<20;i++)g[i]=0;
    g[fw->version>=0x04000000?14:13]=1; // request one compute endpoint
    g[20]=1; // AS1
    g[1]=~0u;
    g[2]=q->go[2]^(1u<<q->stream);
    g[0]=1|(~q->go[0]&16);
    csf_group_notify(fw,b);
}
// A group interrupt can report a state transition before the stream drains.
// Return 1 for completion, 0 to keep waiting and -1 for a device error.
static int csf_group_event(MaliFirmware *fw,uintptr_t b){
    MaliQueue *q=&fw->queue;
    unsigned state=q->go[0],changed=state^q->gi[0],irq=q->go[3];
    q->gi[3]=irq;
    dma_acquire();
    uint64_t done=q->extract[0],value=q->fence[0];
    if((changed>>31)||((q->so[0]^q->si[0])&0xcc000000u)||
       done>q->bytes||value>q->sequence||q->fence[1])return -1;
    unsigned events=changed&0x30000000;
    if(events)q->gi[0]^=events;
    if(events)csf_group_notify(fw,b);
    return !(changed&23)&&done==q->bytes&&!q->extract[1]&&value==q->sequence;
}
