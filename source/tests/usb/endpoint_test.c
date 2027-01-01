// Exercise the actual xHCI context and control TRB builders against RAM.
// No PCI, hardware commands, event waits or physical addresses are used.
#include <assert.h>
#include <stdio.h>
#include "native.c"
static UINT32 input[1024],doorbells[2];
static XTrb transfers[256];
static UINT8 data[4096];

static void contexts(XSlot *s,unsigned stride){
    s->host->stride=stride;
    __builtin_memset(input,0xa5,sizeof input);
    s->rx.ep=s->tx.ep=0;
    UINT32 *slot=xcontext(s,0);
    assert(!input[2]&&!slot[3]&&input[3*stride/4]==0xa5a5a5a5&&input[960]==0xa5a5a5a5);
    xendpoint(s,&s->ep0,1,X_CONTROL,64,0);
    assert(input[0]==0&&input[1]==3&&slot[0]>>27==1);
    assert((slot[0]&0xfffff)==s->route&&slot[1]==s->port<<16&&slot[2]==s->tt);
    UINT32 *ctx=input+2*stride/4;
    assert(!ctx[5]&&!ctx[stride/4-1]&&input[960]==0xa5a5a5a5);
    assert(ctx[1]==((64u<<16)|(4u<<3)|6)&&ctx[4]==8);
    assert(ctx[2]==((UINT32)(UINTN)transfers|1)&&!ctx[3]);

    // Unordered endpoint numbers must preserve the highest active DCI.
    slot=xcontext(s,0);
    xendpoint(s,&s->rx,31,X_INTERRUPT_IN,64,3);
    xendpoint(s,&s->tx,3,X_INTERRUPT_IN,8,4);
    assert(input[1]==0x80000009u&&slot[0]>>27==31);
    ctx=input+32*stride/4;
    assert(ctx[0]==3u<<16&&ctx[4]==((64u<<16)|8));
    // High-speed ISO uses three 1024-byte transactions on alternate 1.
    const UINT8 high[]={7,5,0x8f,1,0,0x14,1};
    UsbEndpointPlan plan;
    assert(!usb_endpoint_plan(&plan,high,sizeof high,3,0));
    assert(usb_endpoint_plan(&plan,high,sizeof high,3,1)&&plan.payload==3072);
    xendpoint_plan(s,&s->rx,31,X_ISO_IN,plan);
    assert(ctx[1]==((1024u<<16)|(2u<<8)|(X_ISO_IN<<3)));
    assert(ctx[4]==((3072u<<16)|3072)&&s->rx.payload==3072);
    s->rx.ep=s->tx.ep=0;
    slot=xcontext(s,0);
    xendpoint(s,&s->rx,5,X_BULK_IN,512,0);
    xendpoint(s,&s->tx,6,X_BULK_OUT,512,0);
    assert(input[1]==97&&slot[0]>>27==6);
    ctx=input+7*stride/4;
    assert(ctx[1]==((512u<<16)|(2u<<3)|6)&&ctx[4]==8);

    // Start output beside a higher-numbered capture stream, then remove
    // each direction without adding the surviving endpoint to the command.
    s->rx.ep=7;s->tx.ep=0;
    slot=xcontext(s,0);
    xendpoint(s,&s->tx,2,X_ISO_OUT,192,3);
    ctx=input+3*stride/4;
    assert(input[1]==5&&slot[0]>>27==7);
    assert(ctx[1]==((192u<<16)|8)&&ctx[4]==((192u<<16)|192));
    s->rx.ep=0;
    slot=xcontext(s,0);
    xendpoint(s,&s->rx,7,X_ISO_IN,100,3);
    assert(input[1]==129&&slot[0]>>27==7);
    slot=xcontext(s,1u<<7);
    assert(input[0]==128&&input[1]==1&&slot[0]>>27==2);
    s->rx.ep=0;
    slot=xcontext(s,1u<<2);
    assert(input[0]==4&&input[1]==1&&slot[0]>>27==1);
    // Dropping multiple module endpoints must retain the highest survivor.
    s->extra_mask=(1u<<31)|(1u<<12)|(1u<<5);
    slot=xcontext(s,(1u<<31)|(1u<<5));
    assert(slot[0]>>27==12);
    slot=xcontext(s,s->extra_mask);
    assert(slot[0]>>27==2);
    s->extra_mask=0;
}
static void controls(XSlot *s){
    EngineChannel *c=&s->ep0.channel;
    UINT64 status=xcontrol_post(s,0x680,0x100,0,data,18);
    assert(channel_pending(c)==1&&c->end);
    assert(!xcontrol_post(s,0x680,0x100,0,data,18)&&s->ep0.tail==3);
    assert(doorbells[1]==1&&status==(UINTN)transfers[2]);
    assert(transfers[0][0]==0x01000680&&transfers[0][1]==(18u<<16));
    assert((transfers[0][3]>>16)==3&&(transfers[1][3]>>16)==1&&!(transfers[2][3]>>16));
    assert(channel_retire(c,channel_ticket(c)));
    status=xcontrol_post(s,0x0122,0x100,3,data,3);
    assert(status==(UINTN)transfers[5]&&transfers[3][1]==0x00030003);
    assert((transfers[3][3]>>16)==2&&!(transfers[4][3]>>16)&&(transfers[5][3]>>16)==1);
    assert(channel_retire(c,channel_ticket(c)));
    status=xcontrol_post(s,0x0b01,0,5,data,0);
    assert(status==(UINTN)transfers[7]&&!(transfers[6][3]>>16)&&(transfers[7][3]>>16)==1);
    s->cls=USB_HID;s->protocol=1;s->iface=9;s->led_sent=~0u;
    xled(s);assert(!s->led_pending&&s->ep0.tail==8);
    assert(channel_retire(c,channel_ticket(c)));
    xled(s);
    assert(s->led_pending==(UINTN)transfers[10]&&transfers[8][0]==0x02000921);
    assert(transfers[8][1]==0x10009&&transfers[9][0]==(UINT32)(UINTN)(data+3072));
    xled(s);assert(s->ep0.tail==11);
    assert(c->end&&channel_pending(c)==1);
    XSlot *slots[]={s};
    s->host->slots_used=slots;s->host->used=1;
    assert(!xpick(s->host,c->end-1)&&s->host->due==c->end&&xpick(s->host,c->end)==1);
    xtransfer_event(s->host,s->led_pending,1,3,1,0);
    assert(s->led_pending&&channel_live(c));
    xtransfer_event(s->host,s->led_pending,1,1,1,0);
    assert(!s->led_pending&&!channel_busy(c));
    s->host->slots_used=NULL;s->host->used=0;
}
static void hotplug(void){
    UINT32 regs[272]={0};
    RootPort ports[3]={0};
    XHost host={.op=(UINT8*)regs,.ports=2,.root=ports,.state=X_RUNNING,.address_port=1};
    RootPort *p=ports+1;
    UINT32 *reg=(void *)xport(&host,1);
    hz=1000000;
    p->phase=ROOT_RESET;p->due=ticks()+hz;
    assert(root_allowed(&host,1)&&!root_allowed(&host,2));
    // The completion interrupt starts recovery, without releasing address zero.
    UINT64 before=ticks();
    *reg=(1u<<21)|3;
    xchange(&host,1);
    assert(p->phase==ROOT_RECOVER&&p->due>=before+hz/50&&host.due==1);
    assert(!root_allowed(&host,2));
    *reg=1u<<17;
    xchange(&host,1);
    assert(!p->phase&&!p->due&&root_allowed(&host,2));
    // A hub can reserve the same port number independently. A replug
    // invalidates a pending probe but cannot steal that reservation.
    XSlot disk={.port=1,.probe_due=321},hub={.port=2};
    XSlot *slots[]={&disk,&hub};
    host.slots_used=slots;host.used=2;
    host.address_hub=&hub;host.address_port=1;
    *reg=(1u<<17)|1;
    xchange(&host,1);
    assert(disk.retiring&&!disk.probe_due&&p->due&&!root_allowed(&host,1));
    retire_branch(&host,2,0);
    assert(!host.address_port&&!host.address_hub&&root_allowed(&host,1));
    puts("PASS root reset IRQ, recovery, disconnect, stale probes and hub address ownership");
}
int main(void){
    hz=1000000;
    XHost host={.db=(UINT8*)doorbells};
    XSlot s={.host=&host,.slot=1,.port=4,.route=0x32,.speed=1,.tt=513,
             .input=(void *)input,.data=data,.ep0={transfers,0,1}};
    s.rx=s.tx=s.ep0;
    contexts(&s,32);contexts(&s,64);controls(&s);hotplug();
    puts("PASS xHCI contexts, bidirectional ISO masks, control directions and LED submission");
}
