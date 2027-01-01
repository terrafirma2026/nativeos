// One unambiguous segment-zero unit. Inherited tables are copied before
// switching the hardware root. Unclaimed active requesters keep their entries.
#include "endpoint.h"
#include "core/memory/domain.h"
static struct {
    volatile uint64_t *reg,*iotlb;
    uint64_t *root,*queue,cap;
    volatile uint64_t complete;
    unsigned tail,pages,limit;
    uint8_t reserved[MAX_DEVICES+1];
} remap;
static int remap_wait(volatile void *p,uint32_t mask,uint32_t value){
    return io_register(p,4,mask,value,ticks_ms(10),ticks_us(10));
}
static void amd_command(uint64_t op,uint64_t arg){
    uint64_t *slot=remap.queue+remap.tail/8;
    slot[0]=op;slot[1]=arg;
    remap.tail=(remap.tail+16)&4095;
}
static int domain_sync(DmaDomain *d,int context){
    volatile uint64_t *r=remap.reg;
    if(context&&d)domain_clean((const void *)d->slot,16);
    dma_release();
    if(domains->amd){
        // Invalidate DTE, then all translations including cached directories.
        if(context)amd_command((2ULL<<60)|d->rid,0);
        amd_command((3ULL<<60)|((uint64_t)d->id<<32),0x7ffffffffffff003ULL);
        remap.complete=0;
        amd_command((1ULL<<60)|(uintptr_t)&remap.complete|5,1);
        dma_publish32((volatile uint32_t *)(r+0x2008/8),remap.tail);
        return remap_wait(&remap.complete,~0u,1);
    }
    // Legacy VT-d register invalidations. No queued-invalidation engine.
    if(context){
        r[5]=(1ULL<<63)|(1ULL<<61);
        if(!remap_wait((volatile uint32_t *)(r+5)+1,1u<<31,0)||
           ((r[5]>>59)&3)!=1)return 0;
    }
    *remap.iotlb=(1ULL<<63)|(1ULL<<60)|(((remap.cap>>54)&3)<<48);
    return remap_wait((volatile uint32_t *)remap.iotlb+1,1u<<31,0)&&
           ((*remap.iotlb>>57)&3)==1;
}
static unsigned domain_index(uint16_t rid){
    Device *d=pci_device(0x80000000u|((unsigned)rid<<8));
    return d?(unsigned)(d-devices):MAX_DEVICES;
}
static int domain_present(const DmaDomain *d){
    Device *endpoint=devices+(d-domains->devices);
    return (uint16_t)(endpoint->key>>8)==d->rid&&pci_endpoint(endpoint);
}
static int domain_attach(DmaDomain *d){
    if(!remap_covers(d->rid))return 0;
    uint32_t key=0x80000000u|((unsigned)d->rid<<8);
    if(!domain_present(d))return 0;
    unsigned id=d->id?d->id:1;
    if(!d->id)while(id<=remap.limit&&remap.reserved[id])id++;
    if(id>remap.limit)return 0;
    uint64_t *slot;
    if(domains->amd){
        if((d->rid>>7)>=remap.pages)return 0;
        slot=remap.root+d->rid*4;
        if((slot[0]&(1ULL<<55))||(slot[1]&~65535ULL)||slot[2]||slot[3])return 0;
    }else{
        uint64_t *bus=remap.root+2*(d->rid>>8);
        if(!bus[0]){
            uint64_t *table=dma_table(1);
            if(!table)return 0;
            dma_release();*bus=(uintptr_t)table|1;domain_clean(bus,1);
        }
        slot=(uint64_t *)(uintptr_t)(*bus&IO_ADDRESS)+2*(d->rid&255);
        if((slot[0]&1)&&((slot[0]>>2)&1))return 0; // device-TLB context
    }
    // Drivers explicitly re-enable bus mastering after programming their
    // buffers. Never change a live context under a pending PCIe request.
    uint16_t cmd=pci_read(key,4);
    if(cmd&4){
        pci_write16(key,4,cmd&~4u);
        if(pci_read(key,4)&4)return 0;
    }
    unsigned exp=pci_caps(key).express;
    if(exp&&(pci_read(key,exp+8)&(1u<<21)))return 0;
    d->root=dma_table(1);
    if(!d->root)return 0;
    remap.reserved[id]=1;d->id=id;d->slot=slot;
    if(slot[0]&1){
        slot[0]=domains->amd?1:0;
        if(!domain_sync(d,1))goto failed;
    }
    slot[1]=domains->amd?id:(id<<8)|(domains->levels-2);
    dma_release();
    slot[0]=(uintptr_t)d->root|(domains->amd?AMD_RW|(domains->levels<<9)|3:1);
    if(domain_sync(d,1))return 1;
failed:
    dma_guard.failed=1;
    return 0;
}
static int copy_contexts(uint64_t *out,uint64_t address,unsigned stride){
    const volatile uint64_t *p=iommu_page(address);
    if(!p)return 0;
    for(unsigned i=0;i<512;i+=stride){
        for(unsigned j=0;j<stride;j++)out[i+j]=p[i+j];
        if(!(out[i]&1))continue;
        unsigned did=(out[i+1]>>(stride==4?0:8))&65535;
        if(did<=remap.limit)remap.reserved[did]=1;
    }
    return 1;
}
static int intel_manage(void){
    volatile uint64_t *r=remap.reg;
    volatile uint32_t *g=(volatile uint32_t *)r+6;
    uint64_t cap=r[1],ext=r[2];
    unsigned off=((ext>>8)&1023)*16+8;
    // Require legacy tables, no required write-buffer flush,
    // queued invalidations, interrupt remapping or in-flight commands.
    if(!(ext&1)){
        CpuId cpu=cpu_leaf(1,0);
        if(!(cpu.d&(1u<<19))||((cpu.b>>8)&255)!=8)return 0;
        domains->flush=64;
    }
    if((cap&16)||off<0x88||off>=4096||(g[1]&0x07ffffff)||
       (r[5]>>63)||(r[off/8]>>63)||(cap&7)>6)return 0;
    domains->levels=(cap&1024)?4:(cap&512)?3:0;
    if(!domains->levels)return 0;
    domains->max_leaf=intel_leaf_level(cap);
    remap.cap=cap;remap.iotlb=r+off/8;
    // CAP.ND encodes 4, 6, 8, ... 16 domain-ID bits. Reserve ID zero.
    remap.limit=(1u<<(4+2*(cap&7)))-1;
    if(remap.limit>MAX_DEVICES)remap.limit=MAX_DEVICES;
    remap.root=dma_table(1);
    if(!remap.root)return 0;
    if(dma_count){
        const volatile uint64_t *prior=iommu_page(dma_units[0].root);
        if(!prior)return 0;
        for(unsigned i=0;i<512;i+=2){
            uint64_t root=prior[i];
            if(!(root&1))continue;
            if((root&~(IO_ADDRESS|1))||prior[i+1])return 0;
            uint64_t *ctx=dma_table(1);
            if(!ctx)return 0;
            remap.root[i]=(uintptr_t)ctx|1;
            if(!copy_contexts(ctx,root&IO_ADDRESS,2))return 0;
            domain_clean(ctx,4096);
        }
    }
    domain_clean(remap.root,4096);
    uint32_t command=g[1]&0x90000000u;
    dma_release();
    r[4]=(uintptr_t)remap.root;
    g[0]=command|(1u<<30);
    if(!remap_wait(g+1,1u<<30,1u<<30)||r[4]!=(uintptr_t)remap.root||
       !domain_sync(NULL,1))return -1;
    if(!dma_count)g[0]=command|(1u<<31);
    return remap_wait(g+1,1u<<31,1u<<31)?1:-1;
}
static int amd_manage(void){
    volatile uint64_t *r=remap.reg;
    uint64_t control=r[3];
    if(span_type(mapping_types,(uintptr_t)r+8192,4096)!=MT_UC||
       (control&((7ULL<<34)|(1ULL<<16)))||(r[4]&1))return 0;
    if(control&4096){
        if(!dma_count||!(r[0x2020/8]&16)||r[0x2000/8]!=r[0x2008/8])return 0;
    }else if(r[0x2020/8]&16)return 0;
    domains->levels=4;domains->max_leaf=3;
    remap.limit=MAX_DEVICES;
    // One 32-byte entry per requester, rounded to a 4 KiB table boundary.
    unsigned n=1;
    for(unsigned i=0;i<device_count;i++){
        unsigned pages=((devices[i].key>>15)&511)+1;
        if(pages>n)n=pages;
    }
    if(dma_count)n=(dma_units[0].root&511)+1;
    remap.pages=n;
    remap.root=dma_table(n);
    remap.queue=dma_table(1);
    if(!remap.root||!remap.queue)return 0;
    if(dma_count){
        for(unsigned i=0;i<n;i++)
            if(!copy_contexts(remap.root+i*512,(dma_units[0].root&IO_ADDRESS)+4096*i,4))return 0;
    }else for(unsigned i=0;i<n*512;i+=4)remap.root[i]=1; // valid, no translation granted
    uint64_t base=(uintptr_t)remap.root|(n-1);
    // Stop only an empty inherited command queue. Translation stays on.
    if(control&4096){
        r[3]=control&~4096ULL;
        if(!remap_wait(r+0x2020/8,16,0)||r[0x2000/8]!=r[0x2008/8])return -1;
    }
    dma_release();
    r[0]=base;
    r[1]=(uintptr_t)remap.queue|(8ULL<<56);
    r[0x2000/8]=0;r[0x2008/8]=0;
    if(r[0]!=base||r[1]!=((uintptr_t)remap.queue|(8ULL<<56)))return -1;
    r[3]=control|0x1401; // coherent table walks, command queue, translation
    return (r[3]&0x1401)==0x1401&&remap_wait(r+0x2020/8,16,16)?1:-1;
}
static void iommu_manage(void){
    if(!clock_ready||!remapper.eligible||hardware.pci_incomplete)return;
    domains=(void *)dma_table((sizeof(*domains)+4095)/4096);
    if(!domains)return;
    domains->amd=remapper.amd;
    remap.reg=(volatile uint64_t *)(uintptr_t)remapper.base;
    int status=domains->amd?amd_manage():intel_manage();
    if(!status){
        // No register was changed. Reclaim only our unpublished copies.
        if(!domains->amd&&remap.root){
            for(unsigned i=0;i<512;i+=2)
                if(remap.root[i])pages_put(remap.root[i]&IO_ADDRESS);
        }
        if(remap.root)pages_put((uintptr_t)remap.root);
        if(remap.queue)pages_put((uintptr_t)remap.queue);
        pages_put((uintptr_t)domains);domains=NULL;
        return;
    }
    if(status<0){
        dma_guard.allows=iommu_block;dma_guard.mode="blocked / remap startup";
        return;
    }
    dma_guard.mode=domains->amd?"AMD-Vi / Native":"VT-d / Native";
    dma_guard.allows=domain_admit;
    dma_guard.retire=domain_retire;
}
