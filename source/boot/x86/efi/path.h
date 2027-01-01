#pragma once
// The Dell development image boots directly from an NVMe partition.
static int storage_namespace(EFI_DEVICE_PATH *node,UINT32 *ns){
    if(node->Type!=MESSAGING_DEVICE_PATH||node->SubType!=0x17||DevicePathNodeLength(node)!=16)return 0;
    *ns=u32le((UINT8 *)node+4);
    return *ns&&*ns!=UINT32_MAX;
}
static int storage_partition(EFI_DEVICE_PATH *node,BootDisk *disk){
    if(!node||node->Type!=MEDIA_DEVICE_PATH||node->SubType!=MEDIA_HARDDRIVE_DP||
       DevicePathNodeLength(node)!=42||!IsDevicePathEnd(NextDevicePathNode(node)))return 0;
    const UINT8 *hd=(const UINT8 *)node;
    if(hd[40]!=2||hd[41]!=2)return 0;
    disk->part=u32le(hd+4);
    disk->first=u64le(hd+8);
    disk->count=u64le(hd+16);
    cp(disk->guid,hd+24,16);
    return 1;
}
// Match the PCI controller immediately preceding the boot namespace. Do not
// probe unrelated controllers or guess an NSID when the path is ambiguous.
static void storage_prepare(EFI_LOADED_IMAGE *image){
    nv.stage=1;
    if(!image||!image->DeviceHandle)return;
    EFI_DEVICE_PATH *node=DevicePathFromHandle(image->DeviceHandle);
    EFI_HANDLE ctl=NULL;
    EFI_PCI_IO_PROTOCOL *io=NULL;
    if(!node||EFI_ERROR(BS->LocateDevicePath(&PciIoProtocol,&node,&ctl))||
       EFI_ERROR(BS->HandleProtocol(ctl,&PciIoProtocol,(VOID**)&io))||!io)return;
    nv.stage=2;
    if(!storage_namespace(node,&nv.ns))return;
    BootDisk *d=&nv.vol.disk;
    if(!storage_partition(NextDevicePathNode(node),d))return;
    EFI_BLOCK_IO *block=NULL;
    if(EFI_ERROR(BS->HandleProtocol(image->DeviceHandle,&BlockIoProtocol,(VOID**)&block))||
       !block||!block->Media||!block->Media->LogicalPartition||!block->Media->MediaPresent||
       block->Media->LastBlock+1!=d->count)return;
    d->bytes=block->Media->BlockSize;
    if(!disk_sector_ok(d->bytes))return;
    nv.stage=3;
    UINTN seg,b,dev,fn;
    UINT32 pci[6];
    if(EFI_ERROR(io->GetLocation(io,&seg,&b,&dev,&fn))||seg||b>255||dev>31||fn>7||
       EFI_ERROR(io->Pci.Read(io,EfiPciIoWidthUint32,0,6,pci)))return;
    if((pci[2]>>8)!=0x010802||(pci[4]&3))return;
    nv.mmio=pci[4]&~15u;
    if(pci[4]&4)nv.mmio|=(UINT64)pci[5]<<32;
    if(nv.mmio&4095)return;
    if(nv.mmio<0x100000||nv.mmio>0x00007fffffff0000ULL)return;
    nv.id=pci[0];nv.pci=0x80000000u|(b<<16)|(dev<<11)|(fn<<8);
    nv.stage=4;
    EFI_PHYSICAL_ADDRESS pa=0xffffffff;
    if(EFI_ERROR(BS->AllocatePages(AllocateMaxAddress,EfiLoaderData,sizeof(StoragePages)/4096,&pa)))return;
    nv.dma=(StoragePages *)(UINTN)pa;
    zero((UINT8 *)nv.dma,sizeof(StoragePages));
    nv.stage=5;
}
