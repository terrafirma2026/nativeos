// Cache firmware BAR lengths before handing over the device inventory.
static void pci_firmware(EFI_PCI_IO_PROTOCOL *io,UINTN seg,UINTN bus,UINTN slot,UINTN func,UINT32 *cfg){
    if(seg||bus>255||slot>31||func>7)return;
    if(device_count>=MAX_DEVICES){hardware.pci_incomplete=1;return;}
    Device *d=&devices[device_count++];
    d->key=0x80000000u|(bus<<16)|(slot<<11)|(func<<8);d->id=cfg[0];
    if(((cfg[3]>>16)&127)||!io->GetBarAttributes)return;
    d->assigned=1;
    for(unsigned i=0;i<6;i++)d->bar[i]=cfg[4+i];
    for(unsigned i=0;i<6;i++){
        VOID *resources=NULL;
        if(d->bar[i]&&!EFI_ERROR(io->GetBarAttributes(io,i,NULL,&resources))&&resources){
            UINT8 *r=resources;
            if(r[0]==0x8a&&u16le(r+1)==43&&r[3]==0&&u64le(r+14)==pci_base(d,i))
                d->length[i]=u64le(r+38);
            FreePool(resources);
        }
        if((d->bar[i]&7)==4)i++;
    }
}
static void pci_snapshot(void){
    EFI_HANDLE *all=NULL;UINTN n=0;
    EFI_STATUS s=BS->LocateHandleBuffer(ByProtocol,&PciIoProtocol,NULL,&n,&all);
    if(EFI_ERROR(s))return;
    for(UINTN i=0;i<n;i++){
        EFI_PCI_IO_PROTOCOL *p;
        UINTN seg,b,d,f; UINT32 cfg[12];
        if(EFI_ERROR(BS->HandleProtocol(all[i],&PciIoProtocol,(VOID**)&p))||
           EFI_ERROR(p->GetLocation(p,&seg,&b,&d,&f))||
           EFI_ERROR(p->Pci.Read(p,EfiPciIoWidthUint32,0,12,cfg)))continue;
        pci_firmware(p,seg,b,d,f,cfg);
    }
    FreePool(all);
}
