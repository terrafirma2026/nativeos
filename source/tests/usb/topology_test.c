// RAM-backed xHCI rings. Exercise the same selection and hub control paths
// as Native with no actual PCI access, USB traffic or elapsed-time waits.
#include <assert.h>
#include <stdio.h>
#include "native.c"

static XTrb events[256],control[256],interrupt[256];
static UINT32 regs[288],intr[16],db[4];
static UINT8 data[4096] __attribute__((aligned(4096)));
int ws_usb_mount(unsigned i){(void)i;assert(0);return 0;}
void ws_usb_remove(unsigned i){(void)i;assert(0);}
static unsigned callbacks;
static void irq_callback(UsbTransfer *r,enum UsbDeviceEvent event,unsigned actual){
    assert(!r->queued&&event==USB_DEV_COMPLETE&&actual==1);
    if(++callbacks==USB_CALLBACK_BUDGET+1){usb_notices[2]++;usb_irqs++;}
}
static void hosts(void){
    static XHost hc[4];
    static XTrb burst[256];
    RootPort roots[4][3]={0};
    xhosts=hc;xhost_count=4;
    for(unsigned i=0;i<4;i++){
        if(i==1){hc[i].state=X_NO_IRQ;continue;}
        hc[i]=(XHost){.state=X_RUNNING,.mode=1,.cycle=1,.events=events,.source=i<2?i:2,
                      .op=(void*)regs,.root=roots[i],.ports=2};
        roots[i][1].due=roots[i][2].due=1;
        xdeadline(hc+i,1);
    }
    static const unsigned order[]={0,2,3,0,2,3};
    for(unsigned n=0;n<6;n++){
        usb_notices[0]++;usb_notices[1]++;usb_notices[2]++;usb_irqs++;
        usb_service();
        assert(!roots[order[n]][1+n/3].due);
        unsigned left=0;
        for(unsigned i=0;i<4;i++)left+=roots[i][1].due+roots[i][2].due;
        assert(left==5-n&&usb_window(ticks(),100,0)==(left?0:100));
        assert(usb_seen==usb_irqs);
    }
    // A shared IRQ can cover more than one event batch on a different
    // host. The next turn must drain it without another interrupt.
    xdeadline(hc,1);roots[0][1].due=1;
    hc[2].events=burst;hc[2].intr=(void*)intr;
    for(unsigned i=0;i<33;i++)burst[i][3]=(37<<10)|1;
    // The unrelated dedicated ring is inaccessible for this shared vector.
    hc[0].events=NULL;
    usb_notices[2]++;usb_irqs++;
    usb_service();
    hc[0].events=events;
    assert(!roots[0][1].due&&hc[2].head==32&&usb_more&&!usb_window(ticks(),100,0));
    // The continuation must touch only the host that exhausted its budget.
    hc[0].events=hc[3].events=NULL;
    usb_service();
    hc[0].events=hc[3].events=events;
    assert(hc[2].head==33&&!hc[2].backlog&&!usb_more&&usb_window(ticks(),100,0)==100);
    // Completing a callback batch does not authorize an unrelated ring
    // read. A new IRQ inside the last callback must survive this turn.
    UsbQueue q={0};
    UsbTransfer requests[USB_CALLBACK_BUDGET+1]={0};
    for(unsigned i=0;i<=USB_CALLBACK_BUDGET;i++){
        requests[i]=(UsbTransfer){.data=data,.done=irq_callback,.bytes=1};
        assert(usb_queue_push(&q,requests+i));
        usb_queue_retire(&host_returns,&q,USB_DEV_COMPLETE,1);
    }
    burst[33][3]=(37<<10)|1;
    usb_service();
    assert(callbacks==USB_CALLBACK_BUDGET&&host_returns.first&&!usb_more);
    assert(!usb_window(ticks(),100,0)&&hc[2].head==33);
    usb_service();
    assert(!host_returns.first&&hc[2].head==33&&usb_seen!=usb_irqs);
    assert(!usb_window(ticks(),100,0));
    usb_service();
    assert(hc[2].head==34&&usb_seen==usb_irqs);
    // A suspended caller can service only the host with remaining work.
    hc[0].events=hc[3].events=NULL;
    burst[34][3]=(37<<10)|1;
    usb_progress(NULL,0);
    assert(hc[2].head==34);
    hc[2].backlog=1;
    usb_progress(NULL,1);
    assert(hc[2].head==35&&!hc[2].backlog);
    // A checkpoint drains the shared notification once. Its reserved
    // owner must still run, without reading either borrowed ring again.
    hc[0].events=hc[3].events=events;
    burst[35][3]=(37<<10)|1;
    usb_notices[2]++;usb_irqs++;usb_progress(hc+2,0);
    assert(hc[2].head==35&&usb_deferred&&!usb_window(ticks(),100,0));
    assert(usb_window(ticks(),100,1)==100);
    hc[0].events=hc[3].events=NULL;
    usb_service();
    assert(hc[2].head==36&&!usb_deferred&&!hc[2].backlog);
    // No scan is legal with no notifications and a clean deadline.
    xhosts=NULL;
    for(unsigned i=0;i<128;i++){
        usb_service();
        assert(usb_window(ticks(),100,0)==100);
    }
    xhost_count=0;
    puts("PASS idle without host traversal, callback backlog and IRQ during dispatch");
}
static void slot_ids(void){
    XSlot a={.port=255},b={.port=31},placeholder={0};
    XSlot *slots[255]={&a,&b,&placeholder};
    XHost hc={.slots=255,.used=3,.slots_used=slots};
    assert(xassign(&hc,0,255)&&!slots[0]&&slots[254]==&a&&hc.used==255);
    assert(!xassign(&hc,1,255)&&!xassign(&hc,1,256)&&!xassign(&hc,1,0));
    assert(xassign(&hc,1,3)&&slots[1]==&placeholder&&slots[2]==&b);
    a.led_pending=0x1234;
    assert(channel_begin(&a.ep0.channel,ticks()+hz));
    xtransfer_event(&hc,0x1234,2,1,1,0);
    assert(a.led_pending);
    xtransfer_event(&hc,0x1234,255,1,1,0);
    assert(!a.led_pending&&!channel_busy(&a.ep0.channel));
    a.retiring=b.retiring=1;
    a.users=usb_pins=1;
    assert(xpick(&hc,1)==3);
    b.port=255;
    assert(!xpick(&hc,1));
    usb_pins=0;
}
static void topology(void){
    RootPort ports[3]={{0},{.due=50},{.due=25}};
    XSlot root={.probe_due=25},child={.route=2,.probe_due=50},
          leaf={.route=0x12,.probe_due=50};
    XSlot *slots[]={&root,NULL,&child,&leaf};
    XHost hc={.root=ports,.ports=2,.used=4,.slots_used=slots};
    assert(!xpick(&hc,24)&&hc.due==25);
    assert(xpick(&hc,25)==2&&hc.due==1);
    static const unsigned order[]={1,2,3,5,6,1};
    for(unsigned i=0;i<6;i++){
        hc.cursor=xpick(&hc,50);
        assert(hc.cursor==order[i]&&hc.due==1);
    }
    retire_branch(&hc,0,0);
    assert(xpick(&hc,50)==6);
    // A failed Disable Slot keeps its resources but cannot hold up siblings.
    leaf.retiring=2;
    assert(xpick(&hc,50)==5);
    slots[2]=NULL;
    assert(xpick(&hc,50)==3);
    hc.used=0;hc.cursor=6;hc.address_port=1;
    assert(!xpick(&hc,25)&&hc.due==50);
    assert(xpick(&hc,50)==1);
}
static void complete(XHost *hc,unsigned status){
    volatile UINT32 *p=hc->events[hc->head];
    UINT64 ptr=(UINTN)control[status];
    p[0]=ptr;p[1]=ptr>>32;p[2]=1<<24;p[3]=(1<<24)|(1<<16)|(32<<10)|1;
}
static void hub(void){
    XHost hc={.op=(void*)regs,.intr=(void*)intr,.db=(void*)db,.events=events,
              .cycle=1,.state=X_RUNNING,.mode=1,.used=1,.slots=2};
    XSlot h={.host=&hc,.cls=USB_HUB,.ready=1,.ports=3,.slot=1,.data=data,
             .in=3,.ep0={control,0,1},.rx={.p=interrupt,.cycle=1,.ep=3,.payload=1,.kind=USB_PIPE_INTERRUPT}};
    XSlot *slot=&h;hc.slots_used=&slot;
    HubState *b=hub_state(&h);
    b->power=1;b->delay=40;
    b->status=usb_host_pipe(&h,0x81,3072,1);
    b->notice=(UsbTransfer){.data=b->status.data,.bytes=1,.context=&h,.done=hub_notice};
    UINT64 start=ticks();
    for(unsigned j=1;j<=3;j++){
        assert(xpick(&hc,start)==1&&b->power==j&&!b->due);
        complete(&hc,2*j-1);
        xhub_service(&h);
        assert(h.ep0.tail==j*2&&!b->notice.queued);
        assert(control[2*j-2][0]==0x80323&&control[2*j-2][1]==j);
    }
    assert(!b->power&&b->due>=start+ticks_ms(40));
    assert(!xpick(&hc,b->due-1)&&hc.due==b->due);
    // Each disconnected port consumes one GET_STATUS. The interrupt
    // transfer is posted only after the whole change bitmap was drained.
    b->due=1;
    for(unsigned j=1;j<=3;j++){
        complete(&hc,h.ep0.tail+2);
        xhub_service(&h);
        assert(h.ep0.tail==6+3*j&&b->cursor==j);
        assert((b->notice.queued!=0)==(j==3));
    }
    assert(!hub_due(&h));
    // Ignore padding in a bitmap, rotate a noisy port behind its peers.
    data[3072]=0xfe;
    assert(channel_pending(&h.rx.channel)==1);
    xtransfer_event(&hc,h.rx.active,h.slot,h.in,1,0);
    assert(!h.rx.active&&b->notice.queued&&!hub_due(&h));
    usb_dispatch(&host_returns);
    assert(!channel_busy(&h.rx.channel));
    assert(h.changes==14&&!b->notice.queued&&hub_due(&h)==1);
    assert(hub_pick(&h,1)==1);h.changes|=2;
    assert(hub_pick(&h,1)==2&&hub_pick(&h,1)==3&&hub_pick(&h,1)==1);
    assert(usb_pipe_submit(&b->status,&b->notice));b->port[2]=(HubPort){.phase=HUB_DEBOUNCE,.due=10};
    hc.address_port=1;
    assert(!hub_due(&h)&&hub_pick(&h,10)>h.ports);
    h.changes=4;assert(hub_pick(&h,10)==2);
    xrelease_address(&hc);
    assert(hub_due(&h)==10&&hub_pick(&h,9)>h.ports&&hub_pick(&h,10)==2);
    // A reset waits for the status endpoint, with one watchdog. A noisy
    // port cannot renew the watchdog or consume another port's reservation.
    HubPort *p=b->port+2;
    complete(&hc,h.ep0.tail+1);
    UINT64 before=ticks();
    hub_port(&h,2,1);
    assert(p->phase==HUB_RESET&&hc.address_hub==&h&&hc.address_port==2);
    UINT64 end=p->due;
    assert(end>=before+ticks_ms(200)&&hub_pick(&h,end-1)>h.ports);
    hub_port(&h,2,17);
    assert(p->due==end&&hub_due(&h)==end);
    h.changes=4;
    assert(hub_pick(&h,end-1)==2);
    hub_port(&h,2,3|(1u<<20));
    assert(p->phase==HUB_RECOVER&&hc.address_port==2);
    hub_port(&h,2,0);
    assert(!hc.address_port&&!p->due);
    *p=(HubPort){.phase=HUB_RESET,.due=1};hc.address_hub=&h;hc.address_port=2;
    hub_port(&h,2,17);
    assert(!hc.address_port&&!p->phase&&!p->due);
    h.retiring=1;xring_stop(&h.rx,1);
    assert(b->notice.queued&&!usb_dispatch(&host_returns)&&!b->notice.queued);
}
// Two companion trees, as on a physical SuperSpeed hub. LS and FS
// functions sit below the USB 2 side, never behind a SuperSpeed link.
// Inject the port statuses and TD completions. Native owns all routing,
// ring handling, callback ordering and branch cancellation.
enum { TIERS=5, FANOUT=7, TREE=TIERS*(FANOUT+1), NODES=2*TREE, BATCH=4 };
static XSlot nodes[NODES],*attached[NODES];
static XTrb rings[NODES][2][2][256];
static _Alignas(4096) UINT8 dma[NODES][4096];
static UsbTransfer jobs[NODES][BATCH];
static unsigned passed,cancelled,epochs[NODES];
static void returned(UsbTransfer *t,enum UsbDeviceEvent result,unsigned n){
    unsigned *epoch=t->context;
    assert(!t->queued&&*epoch);
    if(result==USB_DEV_COMPLETE){assert(n==t->bytes);passed++;}
    else{assert(result==USB_DEV_CANCELLED&&!n);cancelled++;}
}
static void populate(XHost *h,unsigned i){
    unsigned level=i%TREE/(FANOUT+1),port=i%(FANOUT+1),root=i/TREE+1;
    unsigned parent=i-(port?port:FANOUT+1);
    XSlot *p=level||port?attached[parent]:NULL;
    unsigned branch=port?port+1:1;
    unsigned speed=root==2?4:level>=3?1:3;
    if(port&&root==1)speed=port%3==1?2:port%3==2?1:speed;
    XSlot *s=attached[i]=nodes+i;
    *s=(XSlot){.host=h,.port=root,.slot=i+1,.speed=speed,.data=dma[i],.ready=1,
        .route=p?usb_child(p->route,branch):0,.tt=p?usb_translator(p->tt,p->slot,p->speed,branch,speed):0};
    assert(usb_depth(s->route)==level+!!port);
    assert((!!s->tt)==(speed<=2));
    if(!port){
        s->cls=USB_HUB;s->ports=FANOUT+1;
        *hub_state(s)=(HubState){0};
        return;
    }
    unsigned bulk=speed!=2&&(port&1);
    unsigned bytes=bulk?(speed==4?1024:speed==3?512:64):8;
    // Each leaf combines a vendor function and a HID interface. Use an
    // interrupt pipe where the link cannot carry bulk transactions.
    UINT8 cfg[64]={9,2,25,0,2,1,0,128,50,9,4,0,0,1,255,0,0,0,
        7,5,129,bulk?2:3,bytes&255,bytes>>8,bulk?0:8,6,48,0,0,bulk?0:8,0};
    const UINT8 hid[]={9,4,1,0,1,3,1,1,0,9,33,17,1,0,1,34,63,0,
                       7,5,130,3,8,0,8,6,48,0,0,8,0};
    unsigned span=speed==4?31:25;
    __builtin_memcpy(cfg+span,hid,span);cfg[2]=span*2;
    UsbConfig c;
    assert(usb_parse_config(&c,cfg,cfg[2],speed,s->route));
    assert(usb_has(&c.interfaces,0)&&c.count==1&&c.hid[0].in==5);
    unsigned gen=++epochs[i]&1;
    s->rx=(XRing){.p=rings[i][gen][0],.ep=3,.cycle=1,.payload=bytes,
                  .kind=cfg[21],.superspeed=speed==4};
    s->tx=(XRing){.p=rings[i][gen][1],.ep=5,.cycle=1,.payload=c.hid[0].bytes,
                  .kind=USB_PIPE_INTERRUPT,.superspeed=speed==4};
}
static void churn(void){
    static UINT32 bell[NODES+1];
    XHost h={.db=(void *)bell,.slots_used=attached,.slots=NODES,.used=NODES,.ports=2};
    unsigned removed=0;
    for(unsigned i=0;i<NODES;i++)populate(&h,i);
    for(unsigned round=0;round<4096;round++){
        // Alternate root, depth and branch. Occasionally remove the whole root.
        unsigned root=round%2,level=(round/2)%TIERS;
        unsigned parent=root*TREE+level*(FANOUT+1);
        unsigned port=level+1<TIERS&&round%3?1:2+(round/10)%FANOUT;
        XSlot *hub=attached[parent];
        unsigned route=round%17?usb_child(hub->route,port):0;
        for(unsigned i=0;i<NODES;i++){
            XSlot *s=attached[i];
            if(s->ports)continue;
            for(unsigned k=0;k<BATCH;k++){
                UsbTransfer *t=&jobs[i][k];
                assert(!t->queued);
                unsigned address=129+(k&1);
                *t=(UsbTransfer){.data=s->data+1024*k,.bytes=k&1?s->tx.payload:s->rx.payload,
                                 .done=returned,.context=epochs+i};
                assert(usb_host_enqueue(s,address,t)&&!usb_host_enqueue(s,address,t));
            }
            if(epochs[i]>1&&s->rx.tail==1){
                UINT64 active=s->rx.active;
                xtransfer_event(&h,(UINTN)rings[i][!(epochs[i]&1)][0][0],i+1,3,1,0);
                assert(active==s->rx.active);
            }
            if((round+i)&1)xtransfer_event(&h,s->rx.active,i+1,3,1,0);
        }
        if(route){
            hub_port(hub,port,0x10000);
            hub_port(hub,port,0x10001);
            assert(hub_state(hub)->port[port].phase==HUB_DEBOUNCE);
        }else retire_branch(&h,root+1,0);
        unsigned left=0;
        for(unsigned i=0;i<NODES;i++){
            XSlot *s=attached[i];
            int lost=s->port==root+1&&usb_branch(route,s->route);
            assert(s->retiring==(unsigned)lost);
            if(lost){
                left++;
                UINT64 active=s->rx.active;
                xtransfer_event(&h,active,i+1,3,1,0);
                assert(s->rx.active==active);
                xslot_stop(s,1); // controller confirms stop
            }else for(unsigned k=0;k<BATCH;k++){
                XRing *r=k&1?&s->rx:&s->tx;
                if(r->active)xtransfer_event(&h,r->active,i+1,r->ep,1,0);
            }
        }
        assert(left);
        for(unsigned k=0;usb_dispatch(&host_returns);k++)assert(k<NODES*BATCH);
        assert(passed+cancelled==(round+1)*TIERS*2*FANOUT*BATCH);
        for(unsigned i=0;i<NODES;i++)if(!attached[i]->ports)
            for(unsigned k=0;k<BATCH;k++){
                int interrupted=attached[i]->retiring&&(k||!((round+i)&1));
                assert(jobs[i][k].result==(interrupted?USB_DEV_CANCELLED:USB_DEV_COMPLETE));
            }
        unsigned depth=TIERS;
        while(left--){
            unsigned pick=xpick(&h,1);
            assert(pick>h.ports&&pick<=h.ports+NODES);
            unsigned i=pick-h.ports-1;
            XSlot *s=attached[i];
            assert(s->retiring&&!usb_host_callbacks(s)&&!channel_busy(&s->rx.channel)&&!channel_busy(&s->tx.channel));
            assert(usb_depth(s->route)<=depth);
            depth=usb_depth(s->route);attached[i]=NULL;removed++;
        }
        for(unsigned i=0;i<NODES;i++)if(!attached[i])populate(&h,i);
    }
    printf("PASS 4096 mixed-speed hot-plug rounds, %u slot replacements, %u completed, %u cancelled\n",
           removed,passed,cancelled);
}
int main(void){
    hz=3000000000ULL;
    hosts();topology();hub();slot_ids();churn();
    puts("PASS USB host and port fairness, deepest-first retirement, paced hub power, changes and address zero");
}
