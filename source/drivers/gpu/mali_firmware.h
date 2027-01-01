// Valhall command-stream firmware. The caller owns an immutable snapshot.
// AS0 runs the MCU. An optional AS1 holds the GPU command stream and fence.
#include "mali_mmu.h"
enum { CSF_SHARED=0x4000000, CSF_PING=1u<<8, CSF_GLOBAL=1u<<31, CSF_CHANGED=1u<<19 };
typedef struct {
    MaliVm vm;
    volatile uint32_t *gi,*go,*si,*so;
    uint64_t *ring;
    volatile uint64_t *insert,*extract,*fence;
    volatile uint32_t *pixels;
    unsigned stream,slots;
    uint64_t bytes,sequence;
    Display views[BOARD_OUTPUTS];
    unsigned targets,stopping,font_bytes;
    const uint8_t *font;
} MaliQueue;
enum { CSF_JOB_PING, CSF_JOB_FENCE, CSF_JOB_BLIT, CSF_JOB_DISPLAY };
enum { CSF_IO=0x07ffe000, CSF_RING=0x200000, CSF_FENCE=CSF_RING+4096, CSF_CODE=CSF_FENCE+4096 };
typedef struct {
    MaliVm vm;
    MaliQueue queue;
    volatile uint32_t *shared,*in,*out;
    unsigned size,version,ping,boot_seen;
} MaliFirmware;
#include "valhall.h"
static void mali_fw_drop(MaliFirmware *fw){
    if(fw->vm.root)arm_dma_free(fw->vm.root);
    *fw=(MaliFirmware){0};
}
static uint32_t csf_word(const uint8_t *p){
    uint32_t word;
    memcpy(&word,p,sizeof word);
    return word;
}
// Count distinct table pages for the 32-bit MCU on the first pass. The
// second pass populates the same ranges in one DMA allocation.
static int csf_sections(MaliFirmware *fw,const uint8_t *data,unsigned size,unsigned bits,unsigned key,int job){
    if((unsigned)job>CSF_JOB_DISPLAY||size<20||csf_word(data)!=0xc3f13a6e||data[5])return 0;
    unsigned end=csf_word(data+16);
    MaliQueue *q=&fw->queue;
    unsigned levels=mali_levels(bits);
    if(job==CSF_JOB_DISPLAY){
        if(!q->targets)return 0;
        q->font_bytes=arm_mali_font(&q->font);
        if(!q->font||!q->font_bytes||q->font_bytes>65536)return 0;
        for(unsigned i=0;i<BOARD_OUTPUTS;i++)if(q->targets&(1u<<i)){
            uint64_t bytes=valhall_span(q->views+i);
            if(!bytes)return 0;
            levels+=(bytes+0x1fffff)>>21;
        }
    }
    if(end<20||end>size)return 0;
    unsigned spans[64]={0},groups=0,tables=mali_levels(bits)-2,pages=0;
    int code=0,shared=0;
    uint8_t *dst=NULL;
    for(unsigned pass=0;pass<2;pass++){
        for(unsigned pos=20;pos<end;){
            if(end-pos<4)return 0;
            const uint8_t *e=data+pos;
            unsigned h=csf_word(e),len=(h>>8)&255,type=h&255;
            if(len<4||(len&3)||len>end-pos)return 0;
            pos+=len;
            if(type){
                if(type>4&&type!=6&&!(h>>31))return 0;
                continue;
            }
            if(len<24)return 0;
            unsigned flags=csf_word(e+4),va=csf_word(e+8),limit=csf_word(e+12);
            unsigned from=csf_word(e+16),to=csf_word(e+20);
            if(flags&0x3fffffc0u||((va|limit)&4095)||limit<va||
               from>to||to>size||to-from>limit-va)return 0;
            if((flags&32)||limit==va)continue; // protected sections stay absent
            if(!pass){
                if(va==CSF_SHARED){
                    if(shared||(flags&0x40000007)!=0x40000003)return 0;
                    shared=1;
                }
                if((flags&4)&&to>from)code=1;
                unsigned count=(limit-va)>>12;
                if(count>IO_PAGES-pages)return 0;
                pages+=count;
                for(unsigned i=va>>21;i<=((limit-1)>>21);i++){
                    unsigned mask=1u<<(i&31);
                    if(!(spans[i>>5]&mask)){spans[i>>5]|=mask;tables++;}
                    groups|=1u<<(i>>9);
                }
                continue;
            }
            if(va==CSF_SHARED){fw->shared=(volatile uint32_t *)dst;fw->size=limit-va;}
            memcpy(dst,data+from,to-from);
            memset(dst+(to-from),0,(limit-va)-(to-from));
            for(;va<limit;va+=4096,dst+=4096)
                if(!mali_vm_page(&fw->vm,va,dst,flags&2,flags&4))return 0;
        }
        if(pass)break;
        tables+=__builtin_popcount(groups);
        if(!shared||!code||tables>IO_PAGES-pages)return 0;
        unsigned extra=0;
        if(job){
            if(!(spans[1]&(1u<<31)))tables++; // AS0 queue I/O, last 8 KiB of shared VA
            extra=levels+4+(job>=CSF_JOB_BLIT?3:0);
            if(job==CSF_JOB_DISPLAY)extra+=(q->font_bytes+4095)/4096;
            if(tables+extra>IO_PAGES-pages)return 0;
        }
        dst=arm_dma_pages(key,pages+tables+extra);
        if(!dst)return 0;
        if(!mali_vm_init(&fw->vm,dst,tables,bits)){arm_dma_free(dst);return 0;}
        dst+=tables*4096;
    }
    if(job){
        memset(dst,0,8192);
        q->insert=(void *)dst;q->extract=(void *)(dst+4096);
        if(!mali_vm_data(&fw->vm,CSF_IO,dst)||!mali_vm_data(&fw->vm,CSF_IO+4096,dst+4096)||
           !mali_vm_init(&q->vm,dst+8192,levels,bits))return 0;
        dst+=(2+levels)*4096;
        memset(dst,0,8192);
        q->ring=(void *)dst;q->fence=(void *)(dst+4096);
        if(!mali_vm_page(&q->vm,CSF_RING,dst,0,0)||!mali_vm_data(&q->vm,CSF_FENCE,dst+4096))return 0;
        if(job>=CSF_JOB_BLIT)return valhall_prepare(q,dst+8192);
    }
    return 1;
}
// A boot interrupt publishes firmware VAs, never CPU pointers.
static int csf_global(MaliFirmware *fw){
    dma_acquire();
    uint32_t version=fw->shared[0],in=fw->shared[2]-CSF_SHARED,out=fw->shared[3]-CSF_SHARED;
    if((version>>24)<1||(version>>24)>4||((in|out)&3)||in<32||out<32||
       in>fw->size-8||out>fw->size-20||(in<out+20&&out<in+8))return 0;
    fw->in=fw->shared+in/4;
    fw->out=fw->shared+out/4;
    fw->version=version;
    return 1;
}
static unsigned csf_ping_mask(const MaliFirmware *fw){
    return CSF_PING|(fw->queue.vm.root?4:0); // also request core allocation
}
static void csf_notify(uintptr_t b){
    dma_release();
    write32(b+0x80000,1);
}
static void csf_request(MaliFirmware *fw,uintptr_t b,int halt){
    unsigned state=fw->version>=0x04010000;
    unsigned mask=halt?(state?0x7000:1):csf_ping_mask(fw);
    unsigned value=halt?(state?0x1000:1):(~fw->out[0]&mask);
    if(!halt)fw->ping=value;
    fw->in[1]=halt&&!state?0:mask;
    fw->in[0]=(fw->in[0]&~mask)|value;
    csf_notify(b);
}
