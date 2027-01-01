// Only the installed menu supplies a volume. Bind the exact PCI function,
// then let storage_start recheck the partition map, FAT and the volume serial.
static void mb_storage(void){
    const uint8_t *p=info.disk;
    quz_firmware=info.radio;
#ifdef __x86_64__
    if(p&&info.keys){
        __builtin_memcpy(console_keys,info.keys,sizeof console_keys);
        zero(info.keys,sizeof console_keys);
        provisioned=keys_present();
    }
#endif
    if(!p){live_mode=info.hosted?LIVE_HOSTED:LIVE_DIRECT;return;}
    __builtin_memcpy(&binding,p,sizeof binding);
    if(!profile_valid(&binding)||mb32(p+68)!=~crc_feed(~0u,p,68))
        mb_fail("Invalid installed volume");
    nv.pci=mb32(p+56);nv.id=mb32(p+60);nv.ns=binding.ns;
    ahci.selected=!nv.ns;ahci.index=mb32(p+64);
    unsigned bar=nv.ns?0:5;
    Device *dev=pci_device(nv.pci);
    if(!dev||!dev->assigned||dev->id!=nv.id||dev->class_rev>>8!=(nv.ns?0x010802:0x010601)||
       ahci.index>=32||dev->length[bar]<(nv.ns?8192:0x180+128*ahci.index))
        mb_fail("Boot controller changed");
    nv.mmio=pci_base(dev,bar);
    BootDisk *d=&nv.vol.disk;
    d->bytes=profile_bytes(&binding);d->part=binding.part;
    d->first=binding.first;d->count=binding.count;
    __builtin_memcpy(d->guid,binding.guid,16);
    nv.dma=(void *)(uintptr_t)pages_get(sizeof(StoragePages)/4096,1);
    if(!nv.dma)mb_fail("Boot DMA allocation failed");
    zero((UINT8 *)nv.dma,sizeof(StoragePages));
    nv.stage=5;
}
