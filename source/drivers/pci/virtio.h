// Modern VirtIO PCI transport. One shared MSI-X vector per function.
#pragma once
#include "virtqueue.h"
enum { V_ACK=1, V_DRIVER=2, V_DRIVER_OK=4, V_FEATURES_OK=8,
       V_AGREED=V_ACK|V_DRIVER|V_FEATURES_OK };
struct VCommon {
    UINT32 device_select,device_bits,driver_select,driver_bits;
    UINT16 vector,queues;
    UINT8 status,generation;
    UINT16 select,size,irq,enable,offset;
    UINT64 desc,avail,used;
};
_Static_assert(sizeof(VCommon)==56,"virtio PCI common config");
typedef struct {
    volatile VCommon *common;
    volatile UINT8 *notify,*config;
    UINT32 length,multiplier;
} VTransport;
static int virtio_caps(Device *d,VTransport *v){
    unsigned key=d->key,at=pci_read(key,0x34)&255;
    for(unsigned i=0;at&&i<48;i++){
        if(at<64||at>252||(at&3))return 0;
        unsigned header=pci_read(key,at),type=header>>24,next=(header>>8)&255;
        if((header&255)==9&&(type==1||type==2||type==4)){
            unsigned n=(header>>16)&255;
            if(n<(type==2?20u:16u)||at+n>256)return 0;
            unsigned b=pci_read(key,at+4)&255;
            if(b>=6)return 0;
            UINT64 addr=pci_base(d,b),off=pci_read(key,at+8),len=pci_read(key,at+12);
            if(addr<0x100000||addr>=0x7ffe00000000ULL||off+len>d->length[b]||
               (off&3)||len<(type==1?56u:type==2?2u:8u)||!cache_mmio(addr+off,len))return 0;
            volatile void *base=(void *)(UINTN)(addr+off);
            if(type==1)v->common=base;
            if(type==4)v->config=base;
            if(type==2){
                v->notify=base;v->length=len;
                v->multiplier=pci_read(key,at+16);
            }
        }
        at=next;
    }
    return !at&&v->common&&v->notify&&v->config;
}
// Select VERSION_1 and the device-specific low feature bits.
static int virtio_agree(volatile VCommon *c,unsigned bits){
    c->status=V_ACK;
    c->status=V_ACK|V_DRIVER;
    c->device_select=1;
    if(!(c->device_bits&1))return 0;
    c->device_select=0;
    if((c->device_bits&bits)!=bits)return 0;
    c->driver_select=0;c->driver_bits=bits;
    c->driver_select=1;c->driver_bits=1;
    c->status=V_AGREED;
    return c->status==V_AGREED&&c->queues>=2;
}
static int virtio_ready(volatile VCommon *c){
    c->status=V_AGREED|V_DRIVER_OK;
    return c->status==(V_AGREED|V_DRIVER_OK);
}
static int virtio_queue(VTransport *v,VQueue *q,unsigned index,unsigned count){
    volatile VCommon *c=v->common;
    if(index>=c->queues||!count||count>VQ_CAPACITY||(count&(count-1)))return 0;
    c->select=index;
    UINT64 off=(UINT64)c->offset*v->multiplier;
    if(c->enable||c->size<count||(off&1)||off+2>v->length)return 0;
    q->notify=(volatile UINT16 *)(v->notify+off);
    c->size=count;
    c->irq=0;
    if(c->irq||c->size!=count)return 0;
    c->desc=(UINTN)q->mem->desc;
    c->avail=(UINTN)&q->mem->flags;
    c->used=(UINTN)&q->mem->device_flags;
    c->enable=1;
    return c->enable==1;
}
