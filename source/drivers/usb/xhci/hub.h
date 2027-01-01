// Hub-only state lives in the slot's existing page, between the control
// response and the change bitmap. No extra allocation on HID or disk slots.
typedef struct {UINT64 due;unsigned phase;} HubPort;
typedef struct {
    UINT64 due;
    unsigned power,delay,cursor;
    HubPort port[USB_HUB_PORTS+1];
    UsbPipe status;
    UsbTransfer notice;
} HubState;
static HubState *hub_state(XSlot *s){return (void *)(s->data+1024);}
_Static_assert(sizeof(HubState)<=2048,"hub page layout");
// The interrupt bitmap owns a separate slice from hub control requests.
// Dismiss stale completions after branch removal, even on rapid replug.
static void hub_notice(UsbTransfer *t,enum UsbDeviceEvent event,unsigned got){
    XSlot *h=t->context;
    if(h->retiring)return;
    if(event!=USB_DEV_COMPLETE){retire_branch(h->host,h->port,h->route);return;}
    if(got)h->changes|=(t->data[0]|(got>1?t->data[1]<<8:0))&((2u<<h->ports)-1);
    xdeadline(h->host,1);
}
static int xhub_bind(XSlot *s,UsbInterface f){
    unsigned bytes=f.bytes<2?f.bytes:2;
    unsigned ss=s->speed>=4;
    if(ss&&!usb_host_setup(s,(UsbSetup){0x20,12,usb_depth(s->route),0,0}))return 0;
    UINT8 *a=s->data;
    if(!usb_host_setup(s,(UsbSetup){0xa0,6,ss?0x2a00:0x2900,0,ss?12:7})||
       a[1]!=(ss?0x2a:0x29)||!a[2]||a[2]>USB_HUB_PORTS||bytes*8<=a[2])return 0;
    s->ports=a[2];
    unsigned delay=a[5]*2+20;
    if(!usb_host_hub(s,f,a[3]))return 0;
    // Power one port per topology turn. Start power-good timing only
    // after the last successful request, before any port status reads.
    UsbPipe pipe=usb_host_pipe(s,usb_address_from_dci(f.in),3072,bytes);
    if(!pipe.data)return 0;
    *hub_state(s)=(HubState){.power=1,.delay=delay,.status=pipe,
        .notice={.data=pipe.data,.bytes=bytes,.context=s,.done=hub_notice}};
    xdeadline(s->host,1);
    return 1;
}
static int hub_status(XSlot *h,unsigned port,UINT32 *status){
    if(!usb_host_control(h,(UsbSetup){0xa3,0,0,port,4}))return 0;
    UINT32 st=u32le(h->data);*status=st;
    // USB 2 changes 0..4 use features 16..20. USB 3 assigns distinct
    // selectors to warm reset, link state and configuration error.
    static const UINT8 ss_features[8]={16,0,0,19,20,29,25,26};
    for(unsigned changes=(st>>16)&(h->speed>=4?0xffu:31u);changes;changes&=changes-1){
        unsigned k=__builtin_ctz(changes);
        unsigned f=h->speed>=4?ss_features[k]:16+k;
        if(f&&!usb_host_control(h,(UsbSetup){0x23,1,f,port,0}))return 0;
    }
    return 1;
}
// Wait on the same deadline queue as network and HID. A reset completion
// interrupt may arrive before its timer. Never shorten debounce or recovery.
enum { HUB_IDLE,HUB_DEBOUNCE,HUB_RESET,HUB_RECOVER };
static void hub_port(XSlot *h,unsigned j,UINT32 st){
    XHost *hc=h->host;
    HubPort *p=hub_state(h)->port+j;
    unsigned route=usb_child(h->route,j),bit=1u<<j;
    if(!route)return;
    XSlot *child=xfind(hc,h->port,route);
    if((st&0x10000)||!(st&1)||(st&8)||(child&&!(st&2))){
        if(child)retire_branch(h->host,h->port,route);
        if(hc->address_hub==h&&hc->address_port==j)xrelease_address(hc);
        *p=(HubPort){0};h->waiting&=~bit;
        if(st&0x10000)xport_change(hc,h->port,st);
        if(!(st&1)||(st&8))return;
        child=NULL;
    }
    if(child)return;
    UINT64 now=ticks();
    if(p->phase==HUB_IDLE){
        p->phase=HUB_DEBOUNCE;p->due=now+ticks_ms(100);
        return;
    }
    if(p->phase!=HUB_RESET&&tick_before(now,p->due))return;
    if(p->phase==HUB_RESET){
        if((st&18)!=2){
            if(tick_before(now,p->due))return;
            xrelease_address(hc);*p=(HubPort){0};return;
        }
        p->phase=HUB_RECOVER;p->due=now+ticks_ms(10);
        return;
    }
    // USB devices share address zero from reset through Address Device.
    // Debounce all ports concurrently but allow only one reset at a time.
    // The host's topology task owns address zero while xbind is parked.
    if(p->phase==HUB_DEBOUNCE&&hc->address_port)return;
    if(p->phase==HUB_RECOVER)xrelease_address(hc);
    unsigned index=xfree_index(hc);
    if(index>=hc->slots){h->waiting|=bit;*p=(HubPort){0};return;}
    if(p->phase==HUB_DEBOUNCE){
        *p=(HubPort){0};
        if(usb_host_setup(h,(UsbSetup){0x23,3,4,j,0})&&!h->retiring){
            hc->address_hub=h;hc->address_port=j;
            // The status pipe wakes us on reset change. Keep a single
            // watchdog for a missed notification or an unresponsive port.
            p->phase=HUB_RESET;p->due=ticks()+ticks_ms(200);
        }
        return;
    }
    *p=(HubPort){0};
    if(h->retiring||(st&19)!=3)return;
    unsigned speed=h->speed>=4?4:(st&512)?2:(st&1024)?3:1;
    unsigned tt=usb_translator(h->tt,h->slot,h->speed,j,speed);
    xbind(hc,index,h->port,route,speed,tt);
}
static UINT64 hub_deadline(XSlot *h,HubPort *p){
    return h->host->address_port&&p->phase==HUB_DEBOUNCE?0:p->due;
}
static UINT64 hub_due(XSlot *h){
    HubState *b=hub_state(h);
    if(b->power)return 1;
    if(b->due)return b->due;
    if(h->changes||!b->notice.queued)return 1;
    UINT64 next=0;
    for(unsigned j=1;j<=h->ports;j++){
        UINT64 due=hub_deadline(h,b->port+j);
        if(due&&(!next||tick_before(due,next)))next=due;
    }
    return next;
}
// Rotate over hub status (bit zero) and its downstream ports. Clear
// only the selected bit before a control request can drain more events.
static unsigned hub_pick(XSlot *h,UINT64 now){
    HubState *b=hub_state(h);
    unsigned j=b->cursor;
    for(unsigned n=0;n<=h->ports;n++){
        j=j<h->ports?j+1:0;
        UINT64 due=hub_deadline(h,b->port+j);
        if(!(h->changes&(1u<<j))&&(!due||tick_before(now,due)))continue;
        h->changes&=~(1u<<j);
        b->cursor=j;
        return j;
    }
    return h->ports+1;
}
static void xhub_service(XSlot *h){
    HubState *b=hub_state(h);
    if(b->power){
        if(!usb_host_setup(h,(UsbSetup){0x23,3,8,b->power,0}))goto failed;
        if(++b->power>h->ports){
            b->power=0;b->due=ticks()+ticks_ms(b->delay);
        }
        return;
    }
    UINT64 now=ticks();
    if(b->due){
        if(tick_before(now,b->due))return;
        b->due=0;h->changes|=(2u<<h->ports)-2;
    }
    unsigned j=hub_pick(h,now);
    if(!j){
        if(!usb_host_setup(h,(UsbSetup){0xa0,0,0,0,4}))goto failed;
        unsigned changes=h->data[2];
        for(unsigned i=0;i<2;i++)if((changes>>i)&1)
            if(!usb_host_setup(h,(UsbSetup){0x20,1,i,0,0}))goto failed;
    }else if(j<=h->ports){
        UINT32 st;
        if(!hub_status(h,j,&st))goto failed;
        if(!h->retiring)hub_port(h,j,st);
    }
    if(!h->retiring&&!b->notice.queued&&!h->changes&&
       !usb_pipe_submit(&b->status,&b->notice))goto failed;
    return;
failed:
    // A failed status endpoint cannot tell us which children are still live.
    retire_branch(h->host,h->port,h->route);
}
