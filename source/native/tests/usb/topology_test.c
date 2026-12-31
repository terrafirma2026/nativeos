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
static void hosts(void){
    static XHost hc[4];
    static XTrb burst[256];
    RootPort roots[4][3]={0};
    xhosts=hc;xhost_count=4;
    for(unsigned i=0;i<4;i++){
        if(i==1)continue;
        hc[i]=(XHost){.state=X_RUNNING,.mode=1,.cycle=1,.events=events,.due=1,
                      .op=(void*)regs,.root=roots[i],.ports=2};
        roots[i][1].due=roots[i][2].due=1;
    }
    static const unsigned order[]={0,2,3,0,2,3};
    for(unsigned n=0;n<6;n++){
        usb_irqs++;
        usb_service();
        assert(!roots[order[n]][1+n/3].due);
        unsigned left=0;
        for(unsigned i=0;i<4;i++)left+=roots[i][1].due+roots[i][2].due;
        assert(left==5-n&&usb_window(ticks(),100,0)==(left?0:100));
        assert(hc[0].seen==usb_irqs&&hc[2].seen==usb_irqs&&hc[3].seen==usb_irqs);
    }
    // A shared IRQ can cover more than one event batch on a different
    // host. The next turn must drain it without another interrupt.
    hc[0].due=roots[0][1].due=1;
    hc[2].events=burst;hc[2].intr=(void*)intr;
    for(unsigned i=0;i<33;i++)burst[i][3]=(37<<10)|1;
    usb_irqs++;
    usb_service();
    assert(!roots[0][1].due&&hc[2].head==32&&usb_more&&!usb_window(ticks(),100,0));
    usb_service();
    assert(hc[2].head==33&&!usb_more&&usb_window(ticks(),100,0)==100);
    xhosts=NULL;xhost_count=0;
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
    xinput_event(&hc,0x1234,2,1,1,0);
    assert(a.led_pending);
    xinput_event(&hc,0x1234,255,1,1,0);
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
              .cycle=1,.state=X_RUNNING,.mode=1,.used=1};
    XSlot h={.host=&hc,.cls=USB_HUB,.ready=1,.ports=3,.slot=1,.data=data,
             .in=3,.ep0={control,0,1},.rx={.p=interrupt,.cycle=1,.ep=3,.payload=1,.kind=USB_PIPE_INTERRUPT}};
    XSlot *slot=&h;hc.slots_used=&slot;
    HubState *b=hub_state(&h);
    b->power=1;b->delay=40;
    b->notice=(UsbTransfer){.data=data+3072,.bytes=1,.context=&h,.done=hub_notice};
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
    xinput_event(&hc,h.rx.active,h.slot,h.in,1,0);
    assert(!h.rx.active&&b->notice.queued&&!hub_due(&h));
    usb_dispatch(&host_returns);
    assert(!channel_busy(&h.rx.channel));
    assert(h.changes==14&&!b->notice.queued&&hub_due(&h)==1);
    assert(hub_pick(&h,1)==1);h.changes|=2;
    assert(hub_pick(&h,1)==2&&hub_pick(&h,1)==3&&hub_pick(&h,1)==1);
    assert(usb_host_enqueue(&h,0x81,&b->notice));b->port[2]=(HubPort){.phase=HUB_DEBOUNCE,.due=10};
    hc.address_port=1;
    assert(!hub_due(&h)&&hub_pick(&h,10)>h.ports);
    h.changes=4;assert(hub_pick(&h,10)==2);
    xrelease_address(&hc);
    assert(hub_due(&h)==10&&hub_pick(&h,9)>h.ports&&hub_pick(&h,10)==2);
    h.retiring=1;xring_stop(&h.rx,1);
    assert(b->notice.queued&&!usb_dispatch(&host_returns)&&!b->notice.queued);
}
int main(void){
    hz=3000000000ULL;
    hosts();topology();hub();slot_ids();
    puts("PASS USB host and port fairness, deepest-first retirement, paced hub power, changes and address zero");
}
