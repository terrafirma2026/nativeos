#pragma once
#include "../class.h"
#include "../../network/bluetooth/hci.h"
#include "../../network/bluetooth/intel.h"
#include "../../../filesystem/blob.h"
static unsigned (*bt_read)(int,const char *,uint8_t **,unsigned);
static inline void bt_storage_online(void){
    bt_read=ws_read_blob;
    usb_class_scan(0x0a2b8087);
}
typedef struct {unsigned used;uint8_t bytes[257];} BtRx;
typedef struct {
    UsbClass usb;
    NativeTimer timer;
    BtRadio radio;
    BtIntel fw;
    unsigned interrupt,in,out,queued,failed_ep;
    uint8_t next[258];
    BtRx rx[2];
} BtUsb;
static BtUsb *bt_usb(BtRadio *r){return (void *)((uint8_t *)r - offsetof(BtUsb,radio));}
static inline void desktop_bluetooth(void);
static void bt_timeout(NativeTimer *t,uint64_t late){
    (void)late;
    BtUsb *u=(void *)((uint8_t *)t - offsetof(BtUsb,timer));
    bt_fail(&u->radio,275);
}
static void bt_fw_free(BtUsb *u);
static void bt_usb_change(BtRadio *r){
    if(!r->opcode)timer_cancel(&bt_usb(r)->timer);
    if(r->state==BT_FAILED)bt_fw_free(bt_usb(r));
    UsbBinding *b=bt_usb(r)->usb.bound;
    if(b&&r->state==BT_FIRMWARE&&bt_read)b->wake(b->owner);
    desktop_bluetooth();
}
static int bt_usb_send(BtRadio *r,const uint8_t *cmd,unsigned n){
    BtUsb *u=bt_usb(r);
    UsbBinding *b=u->usb.bound;
    if(!b||n>sizeof u->next||u->queued)return 0;
    if(!timer_after_ms(2000,&u->timer))return 0;
    // An interrupt may deliver Command Complete before the EP0 status stage.
    if(b->service){
        __builtin_memcpy(u->next,cmd,n);u->queued=n;return 1;
    }
    return usb_class_service(b,USB_CONTROL,(UsbSetup){0x20,0,0,0,n},1,cmd);
}
static int bt_usb_receive(BtUsb *u,unsigned bulk){
    UsbBinding *b=u->usb.bound;
    unsigned a=bulk?u->in:u->interrupt;
    unsigned n=b->endpoint[usb_dci(a)].payload;
    return n&&usb_class_submit(b,a,n,2+bulk,NULL);
}
static void bt_fw_free(BtUsb *u){
    if(u->fw.image)usb_class_free(u->fw.image);
    if(u->fw.ddc)usb_class_free(u->fw.ddc);
    u->fw.image=u->fw.ddc=NULL;
}
static void bt_fw_send(BtUsb *u){
    BtRadio *r=&u->radio;
    BtIntel *f=&u->fw;
    uint8_t cmd[256];
    int n=ibt_next(f,cmd);
    if(n<0){bt_fail(r,271);return;}
    if(!n){
        // The ROM returns a separate vendor event after the last bulk reply.
        if(!f->accepted&&!bt_usb_receive(u,1)){bt_fail(r,276);return;}
        if(f->accepted&&!f->booting){
            f->booting=1;
            bt_command(r,0xfc01,(uint8_t[]){0,1,0,1,0,0,0,0},8);
        }
        return;
    }
    r->opcode=0xfc09;
    if(!bt_usb_receive(u,1)||!usb_class_submit(u->usb.bound,u->out,n,4,cmd))bt_fail(r,272);
}
static void bt_fw_event(BtUsb *u,unsigned event,const uint8_t *p,unsigned n){
    BtIntel *f=&u->fw;
    BtRadio *r=&u->radio;
    if(event==0xff&&n==5&&p[0]==6&&f->pos==f->size){
        if(p[1]||p[4]){bt_fail(r,273);return;}
        f->accepted=1;
        if(!r->opcode)bt_fw_send(u);
    }else if(event==0xff&&n==7&&p[0]==2&&r->opcode==0xfc01){
        r->opcode=0;ibt_configure(r,f);
    }else if(event==14&&n>=4&&usb_word(p+1)==r->opcode){
        if(p[3]){bt_fail(r,p[3]);return;}
        if(r->opcode==0xfc09){r->opcode=0;bt_fw_send(u);}
        else if(r->opcode==0xfc8b){r->opcode=0;ibt_configure(r,f);}
        else if(r->opcode==0xfc05){
            bt_fw_free(u);r->state=BT_START;bt_event(r,event,p,n);
        }
    }
}
static void bt_usb_events(BtUsb *u,unsigned bulk,const uint8_t *p,unsigned n){
    BtRx *s=u->rx+bulk;
    while(n--){
        s->bytes[s->used++]=*p++;
        if(s->used>=2&&s->used==2u+s->bytes[1]){
            s->used=0;
            if(u->radio.state==BT_LOADING)bt_fw_event(u,s->bytes[0],s->bytes+2,s->bytes[1]);
            else bt_event(&u->radio,s->bytes[0],s->bytes+2,s->bytes[1]);
        }
    }
}
static void bt_usb_event(UsbClass *d,unsigned event){
    BtUsb *u=d->context;BtRadio *r=&u->radio;
    UsbBinding *b=d->bound;
    if(event==USB_CLASS_DETACH){timer_cancel(&u->timer);bt_fw_free(u);return;}
    if(event==USB_CLASS_ATTACH){
        u->timer.fire=bt_timeout;
        r->send=bt_usb_send;r->change=bt_usb_change;
        for(unsigned m=b->mask;m;m&=m-1){
            unsigned ep=__builtin_ctz(m),a=usb_address_from_dci(ep);
            UsbClassEndpoint e=b->endpoint[ep];
            if(e.iface)continue;
            if(e.kind==USB_PIPE_INTERRUPT&&(ep&1))u->interrupt=a;
            if(e.kind==USB_PIPE_BULK){if(ep&1)u->in=a;else u->out=a;}
        }
        if(!u->interrupt||!u->in||!u->out){usb_class_unregister(d);return;}
        if(!bt_usb_receive(u,0)){bt_fail(r,260);return;}
        bt_command(r,b->id==0x0a2b8087?0xfc05:0x0c03,NULL,0);
        return;
    }
    UsbJob *j=b->completed;
    if(r->state==BT_FAILED)return;
    if(j->request.result!=USB_DEV_COMPLETE){u->failed_ep=j->address;bt_fail(r,261);return;}
    if(j->tag==4){if(j->request.actual!=j->request.bytes)bt_fail(r,274);return;}
    if(j->tag==1){
        if(u->queued){
            unsigned n=u->queued;u->queued=0;
            if(!bt_usb_send(r,u->next,n))bt_fail(r,262);
        }
        return;
    }
    unsigned bulk=j->tag==3;
    bt_usb_events(u,bulk,j->request.data,j->request.actual);
    if(r->state!=BT_FAILED&&!bulk&&!bt_usb_receive(u,0))bt_fail(r,263);
}
// Runs on the parked-capable topology task under the slot lock.
static void bt_load(UsbClass *d){
    BtUsb *u=d->context;BtRadio *r=&u->radio;
    BtIntel *f=&u->fw;
    if(!bt_read||r->state!=BT_FIRMWARE||f->attempted||r->variant!=12||r->revision!=16)return;
    f->attempted=1;
    f->size=bt_read(0,"/workspace/firmware/ibt-12-16.sfi",&f->image,1024*1024);
    if(!f->size)return;
    f->ddc_size=bt_read(0,"/workspace/firmware/ibt-12-16.ddc",&f->ddc,4096);
    if(!d->bound||((XSlot *)d->bound->owner)->retiring){bt_fw_free(u);return;}
    if(!timer_after_ms(10000,&u->timer)){bt_fail(r,277);return;}
    r->state=BT_LOADING;
    bt_fw_send(u);
}
