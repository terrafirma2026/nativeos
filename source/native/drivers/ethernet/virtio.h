// Modern PCI transport, one RX/TX pair and a shared MSI-X vector.
// Negotiate MAC, link status and VERSION_1 only: no offloads or merged RX.
#include "../pci/virtio.h"
static int vnet_stop(void){
    volatile VCommon *c=virt.common;
    c->status=0;
    pci_write16(nic_key,4,pci_read(nic_key,4)&~4u);
    return !c->status&&!(pci_read(nic_key,4)&4)&&irq_stop(pci_device(nic_key),&msi_live,NULL);
}
static void vnet_open(Device *d){
    VTransport v={0};
    if(!d->assigned||!d->msix||!clock_ready||(d->class_rev>>8)!=0x020000||
       !device_irq_available(d,NULL)||!dma_region(ring,sizeof *ring,1)||
       !virtio_caps(d,&v)||!dma_access(d->key,ring,sizeof *ring))return;
    UINT16 cmd=pci_read(d->key,4);
    // Firmware may leave bus mastering enabled after ExitBootServices.
    pci_write16(d->key,4,(cmd|0x402)&~4u);
    if((pci_read(d->key,4)&6)!=2)return;
    volatile VCommon *c=v.common;
    c->status=0;
    if(c->status)goto restore;
    if(!virtio_agree(c,(1u<<5)|(1u<<16)))goto restore;
    for(unsigned i=0;i<6;i++)mac[i]=v.config[i];
    if((mac[0]&1)||!(mac[0]|mac[1]|mac[2]|mac[3]|mac[4]|mac[5]))goto restore;
    VRing *queues=dma_alloc32(d->key,(2*sizeof(VRing)+4095)/4096,1);
    if(!queues)goto restore;
    zero((UINT8 *)queues,2*sizeof(VRing));
    virt.rx.mem=queues;
    virt.tx.mem=queues+1;
    nic_key=d->key;
    virt.common=c;
    virt.config=v.config;
    pci_write16(nic_key,4,cmd|0x406);
    if(!device_irq_start(d,VECTOR_ETHER,1,&msi_live)||msi_live!=IRQ_MSIX)goto cancel;
    c->vector=0;
    if(c->vector||!virtio_queue(&v,&virt.rx,0,NR)||!virtio_queue(&v,&virt.tx,1,NT))goto cancel;
    dma_coherent=1;
    ring_init();
    if(!virtio_ready(c))goto cancel;
    vq_notify(&virt.rx,0);
    return;
cancel:
    if(!vnet_stop())stop("VirtIO shutdown unconfirmed");
    ring_cancel();
    pages_put((UINTN)queues);
    nic_key=0;
    zero((UINT8 *)&virt,sizeof virt);
restore:
    c->status=0;
    pci_write16(d->key,4,cmd&~4u);
}
