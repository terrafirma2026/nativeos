// QEMU only. Start with a real, active unit and one mapped EDU page.
// Hand those tables to a fresh instance as reserved firmware memory.
static void vm_remap_handoff(void){
    if(dma_guard.allows!=domain_admit)stop(dma_guard.mode);
    Device *dev=NULL;
    for(unsigned i=0;i<device_count;i++)if(module_edu(devices+i)){dev=devices+i;break;}
    uint64_t base=dev?(uintptr_t)dma_pages(dev->key,1):0;
    if(!base)stop("VM seed domain");
    unsigned slot_index=dev-devices;
    DmaDomain old=domains->devices[slot_index];
    uint64_t entry=old.slot[0];
    static EFI_MEMORY_DESCRIPTOR map[EXTENTS];
    unsigned n=0;
    for(unsigned i=0;i<EXTENTS;i++)if(live[i].end)
        map[n++]=(EFI_MEMORY_DESCRIPTOR){.Type=EfiLoaderData,.PhysicalStart=live[i].first<<12,
            .NumberOfPages=live[i].end-live[i].first};
    zero((UINT8 *)&remap,sizeof remap);
    zero((UINT8 *)&dma_guard,sizeof dma_guard);
    domains=NULL;dma_units=NULL;dma_count=0;
    iommu_start(map,n*sizeof(*map),sizeof(*map));
    if(dma_count!=1||dma_guard.allows!=dma_inherited||
       !dma_inherited(old.rid,base,base+4096))stop("VM active firmware map");
    iommu_manage();
    if(dma_guard.allows!=domain_admit||!remap.reserved[old.id]||old.slot[0]!=entry)
        stop("VM active root switch");
    uint64_t *slot=domains->amd?remap.root+4*old.rid:
        (uint64_t *)(uintptr_t)(remap.root[2*(old.rid>>8)]&IO_ADDRESS)+2*(old.rid&255);
    if(slot==old.slot||slot[0]!=entry||slot[1]!=old.slot[1])stop("VM inherited context");

    // Exercise the QuZ allocator on an idle synthetic PCI function.
    UINT64 before=available;
    UINT8 *arena=quz_buffers(dev);
    DmaDomain *domain=domains->devices+slot_index;
    if(!arena||domain->rid!=old.rid||domain->id==old.id||domain->slot!=slot||
       dma_guard.mapped!=quz_size()/4096)stop("VM QuZ DMA request");
    for(UINTN off=0;off<quz_size();){
        DmaRun run=domain_run(domain,(UINTN)arena+off,(quz_size()-off)>>12,0);
        if(!run.pages)stop("VM QuZ DMA page");
        off+=4096ULL*run.pages;
    }
    if(!pages_put((UINTN)arena)||dma_guard.mapped||domain->root||available!=before||
       old.slot[0]!=entry)stop("VM QuZ DMA release");
}
static DmaDomain *vm_domain(Module *m){
    DmaDomain *d=domains->devices+(m->device-devices);
    if(d->root&&d->rid==(uint16_t)(m->device->key>>8))return d;
    stop("VM missing domain");
    return NULL;
}
static int vm_mapped(DmaDomain *d,void *p){
    return domain_run(d,(uintptr_t)p,1,0).pages==1;
}
