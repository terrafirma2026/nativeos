// Immutable handoff. Publish only after the controller accepts both rings.
#ifndef NATIVE_NVME_PAIR_H
#define NATIVE_NVME_PAIR_H
#include <stdint.h>
enum { NV_PAIR_DEPTH=16, NV_PAIR_READS=4, NV_PAIR_PAGES=2+NV_PAIR_READS, NV_PAIR_WORKERS=3 };
typedef struct {
    uint64_t dma; // Contiguous SQ, CQ and four data pages at +0, +4096, +8192 onwards.
    uint32_t ns;
    uint16_t qid,per_page;
    volatile uint32_t *submit,*complete;
    const volatile uint32_t *status;
} NvWorkerSetup;
// One 4 KiB PRP per command. The caller validates the entire range and
// publishes the tail only after all slots and command IDs have been set.
static inline unsigned nv_payload(uint32_t (*ring)[16],uint16_t *tail,uint16_t *cid,
                                  uint32_t ns,uint64_t buf,uint64_t lba,unsigned count,int write,unsigned per_page){
    unsigned pending=0;
    while(count){
        unsigned n=count>per_page?per_page:count;
        uint32_t *sq=ring[*tail];
        for(unsigned j=0;j<16;j++)sq[j]=0;
        sq[0]=(write?1:2)|((uint32_t)++*cid<<16);
        sq[1]=ns;sq[6]=(uint32_t)buf;sq[7]=buf>>32;
        sq[10]=(uint32_t)lba;sq[11]=lba>>32;
        sq[12]=(n-1)|(write?(1u<<30):0); // force unit access for writes
        *tail=(*tail+1)%NV_PAIR_DEPTH;
        pending=(pending<<1)|1;
        lba+=n;buf+=4096;count-=n;
    }
    return pending;
}
// Modular subtraction keeps the four-command window valid across CID wrap.
static inline unsigned nv_match(unsigned pending,uint16_t last,uint16_t cid){
    uint16_t back=(uint16_t)(last-cid);
    return back<NV_PAIR_READS?pending&(1u<<back):0;
}
#endif
