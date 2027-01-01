// Drive real completion handling with RAM-backed ring and doorbell registers.
#include <assert.h>
#include <stdio.h>
#include "native.c"
static UINT32 doorbell[4];
static XTrb rx[256],keys[256];
static UINT8 page[4096] __attribute__((aligned(4096)));

static UINT64 mouse_trb(MouseInput *m,unsigned i){
    assert(m->stream.posted[i]);
    return (UINTN)rx[m->stream.posted[i]-1];
}
static void host_deadlines(void){
    static XHost hosts[MAX_DEVICES];
    xhosts=hosts;xhost_count=MAX_DEVICES;
    assert(usb_window(100,500,0)==500);
    // Unavailable and failed hosts must not hide a later host's wake.
    hosts[0].state=1;
    XHost *a=hosts+1,*b=hosts+MAX_DEVICES-1;
    a->state=b->state=10;a->mode=2;b->mode=1;
    xdeadline(a,500);xdeadline(b,120);
    assert(usb_window(100,500,0)==20);
    xdeadline(b,0);assert(usb_window(100,500,0)==400);
    usb_irqs++;assert(!usb_window(100,500,0));
    assert(usb_window(100,500,1)==400&&usb_seen!=usb_irqs);
    assert(usb_window(100,8,1)==8&&!usb_window(100,8,0));
    xdeadline(b,104);assert(usb_window(100,8,1)==4);
    usb_more=1;assert(!usb_window(100,8,1));
    usb_more=0;xdeadline(b,0);
    usb_seen=usb_irqs;b->mode=0;b->state=X_NO_IRQ;
    xdeadline(a,0);xdeadline(b,101);
    assert(usb_window(100,hz,0)==hz);
    xdeadline(a,103);assert(usb_window(100,hz,0)==3);
    usb_closing=1;assert(usb_window(100,hz,0)==hz);
    usb_closing=0;
    xdeadline(b,0);
    xhosts=NULL;xhost_count=0;
    puts("PASS xHCI deadlines across full PCI inventory, offline hosts and shared IRQ");
}
int main(void){
    XHost xc={0};xhosts=&xc;xhost_count=1;
    xc.db=(UINT8 *)doorbell;xc.used=1;
    screen.width=desktop_view.w=1600;screen.height=desktop_view.h=900;
    hz=3000000000ULL;
    XSlot slot={.host=&xc},*s=&slot;xc.slots_used=&s;
    s->cls=3;s->protocol=3;s->slot=1;s->ready=1;
    s->data=page;s->mouse=(void *)(page+MOUSE_STATE);
    s->rx=(XRing){.p=rx,.cycle=1,.ep=5,.kind=USB_PIPE_INTERRUPT,.payload=64};
    s->tx=(XRing){.p=keys,.cycle=1,.ep=3,.kind=USB_PIPE_INTERRUPT,.payload=8};
    s->in=3;s->packet=8;
    MouseInput *m=s->mouse;
    mouse_start(s,(UsbInterface){.in=5,.bytes=64,.interval=0});
    assert(doorbell[1]==5&&m->depth==8&&m->interval_us==125);
    s->in=s->rx.ep;xinput_post(s);
    assert(!s->key_pending&&!s->tx.tail&&doorbell[1]==5);
    s->in=3;xinput_post(s);xinput_post(s);
    assert(doorbell[1]==3&&keys[0][0]==(UINT32)(UINTN)(page+KEY_DATA));
    UINT64 kb=s->key_pending;
    assert(channel_pending(&s->rx.channel)==8&&channel_pending(&s->tx.channel)==1);
    xtransfer_event(&xc,mouse_trb(m,0),1,s->in,13,61);
    xtransfer_event(&xc,kb,1,s->rx.ep,1,0);
    assert(!m->reports&&s->key_pending==kb&&channel_pending(&s->rx.channel)==8);
    // Empty storage in a composite device must not disable input or repeat.
    s->cls=USB_STORAGE;s->ready=0;
    for(unsigned i=0;i<8000;i++){
        unsigned j=i%8;
        UINT64 p=mouse_trb(m,j);
        assert(p==(UINTN)rx[i%255]);
        assert(rx[i%255][0]==(UINT32)(UINTN)(page+64*j));
        assert(rx[i%255][2]==64);
        page[64*j+1]=(i&1)?255:1;
        xtransfer_event(&xc,p,1,s->rx.ep,13,61);
        assert(mouse_trb(m,j)!=p&&s->key_pending==kb);
    }
    // A stale TRB, a misaligned pointer and the link TRB own no slice.
    xtransfer_event(&xc,(UINTN)rx[7999%X_RING_DATA],1,s->rx.ep,13,61);
    xtransfer_event(&xc,mouse_trb(m,0)+1,1,s->rx.ep,13,61);
    xtransfer_event(&xc,(UINTN)rx[X_RING_DATA],1,s->rx.ep,13,61);
    assert(channel_pending(&s->rx.channel)==8);
    mouse_rates(m->sample+hz);
    assert(m->rate==8000&&m->reports==8000&&!m->rejected);
    assert(panel.mx==800&&panel.my==450&&!desk.drops);
    // Use real HID completions after placing a shorter screen to the right.
    outputs.count=2;outputs.primary=0;
    outputs.heads[0]=(GpuHead){.fb={.width=800,.height=900}};
    outputs.heads[1]=(GpuHead){.fb={.width=800,.height=600},.x=800,.y=150};
    panel.mx=796;panel.my=149;page[1]=100;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    assert(panel.mx==799&&panel.my==149);
    page[65]=0;page[66]=1;
    xtransfer_event(&xc,mouse_trb(m,1),1,s->rx.ep,13,61);
    page[129]=100;
    xtransfer_event(&xc,mouse_trb(m,2),1,s->rx.ep,13,61);
    assert(panel.mx==899&&panel.my==150);
    outputs.count=0;m->previous=m->reports;
    puts("PASS xHCI mouse reports respect the display seam and cross at the first shared row");
    mouse_rates(m->sample+hz);assert(!m->rate);
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,62);assert(m->rejected==1);
    page[KEY_DATA+2]=HID_A;
    xtransfer_event(&xc,kb,1,s->in,1,0);assert(s->keys==1&&s->key_pending!=kb);
    assert(repeat_due&&repeat_due==s->keyboard.due);
    xc.state=X_RUNNING;xc.mode=1;
    UINT64 first=repeat_due;
    unsigned tail=desk.tail;
    assert(usb_window(first-5,100,0)==5);
    usb_repeats(first-1);
    assert(desk.tail==tail);
    usb_repeats(first);
    assert(desk.tail==(tail+1)%INPUT_QUEUE&&desk.queue[tail].key==HID_A);
    assert((desk.queue[tail].mods&KEY_REPEAT)&&repeat_due>first);
    s->cls=USB_HID;s->ready=1;
    s->retiring=1;
    tail=desk.tail;usb_repeats(repeat_due);
    assert(!repeat_due&&desk.tail==tail);
    puts("PASS one-shot key repeat while parked and cancellation on retirement");
    UINT64 last=mouse_trb(m,1);xtransfer_event(&xc,last,1,s->rx.ep,1,0);
    assert(mouse_trb(m,1)==last&&m->reports==8003);
    s->retiring=0;s->keyboard=(BootKeyboard){0};
    desk.head=desk.tail;desk.dirty=0;panel.buttons=0;
    desk.blank_minutes=1;
    saver_sample(UINT64_MAX-10);
    saver_sample(saver.deadline-1);assert(!saver.blank);
    saver_sample(saver.deadline);assert(saver.blank);
    page[0]=page[1]=page[2]=0;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    assert(saver.blank&&!saver.activity);
    page[0]=1;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    assert(!saver.blank&&m->wake_held&&desk.dirty&&desk.tail==tail);
    page[1]=20;xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    page[0]=page[1]=0;xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    assert(!m->wake_held&&!panel.buttons&&desk.tail==tail);
    saver_sample(100);assert(!saver.blank);
    saver_sample(saver.deadline);assert(saver.blank);
    page[KEY_DATA]=8;page[KEY_DATA+2]=0;
    xtransfer_event(&xc,s->key_pending,1,s->in,1,0);
    assert(!saver.blank&&s->keyboard.wake_held);
    page[KEY_DATA+2]=HID_D;xtransfer_event(&xc,s->key_pending,1,s->in,1,0);
    page[KEY_DATA]=page[KEY_DATA+2]=0;xtransfer_event(&xc,s->key_pending,1,s->in,1,0);
    assert(!s->keyboard.wake_held&&!s->keyboard.due&&desk.tail==tail);
    page[KEY_DATA+2]=HID_A;xtransfer_event(&xc,s->key_pending,1,s->in,1,0);
    assert(desk.tail==(tail+1)%INPUT_QUEUE&&desk.queue[tail].key==HID_A);
    puts("PASS idle timeout wrap, stationary reports, wake-only click and GUI chord, normal typing resumes");
    assert(!panel.pointer_step);
    for(int speed=1;speed<=4;speed++){
        panel.pointer_step=speed-1;
        panel.mx=400;panel.my=300;page[1]=3;page[2]=(UINT8)-2;
        xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
        assert(panel.mx==400+3*speed&&panel.my==300-2*speed);
    }
    panel.mx=1598;panel.my=2;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    assert(panel.mx==1599&&!panel.my);
    puts("PASS pointer speed x1 through x4, signed motion and screen edges");
    // Interleaved report IDs on one endpoint must not generate fake
    // motion, a duplicate key, or an extra DMA submission.
    UINT8 receiver[]={
        5,1,9,6,161,1,133,7,5,7,25,224,41,231,117,1,149,8,129,2,
        117,8,149,1,129,1,25,0,41,101,149,6,129,0,192,
        5,1,9,2,161,1,133,3,9,48,9,49,117,8,149,2,129,6,192};
    assert(hid_parse(&m->layout,receiver,sizeof receiver,64)==(HID_KEYS|HID_POINTER));
    s->in=s->rx.ep;s->key_plan=m->layout.key;
    unsigned before_keys=s->keys,before_mouse=m->reports,before_rejected=m->rejected;
    zero(page,9);page[0]=7;page[3]=HID_B;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,55);
    assert(s->keys==before_keys+1&&m->reports==before_mouse&&m->rejected==before_rejected);
    page[0]=3;page[1]=1;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,61);
    assert(s->keys==before_keys+1&&m->reports==before_mouse+1&&channel_pending(&s->rx.channel)==8);
    page[0]=7;xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,56); // short keyboard
    page[0]=0xff;xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,55); // unknown ID
    assert(m->rejected==before_rejected+2&&m->reports==before_mouse+1&&s->keys==before_keys+1);
    assert(channel_pending(&s->rx.channel)==8&&channel_pending(&s->tx.channel)==1);
    // The same ID may instead carry a keyboard followed by relative X and Y.
    receiver[sizeof receiver-12]=7;
    assert(hid_parse(&m->layout,receiver,sizeof receiver,64)==(HID_KEYS|HID_POINTER));
    s->key_plan=m->layout.key;
    assert(s->key_plan.bytes==11);
    zero(page,11);page[0]=7;page[3]=HID_C;page[9]=1;
    panel.mx=400;panel.pointer_step=0;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,13,53);
    assert(panel.mx==401&&s->keys==before_keys+2&&m->reports==before_mouse+2);
    assert(channel_pending(&s->rx.channel)==8&&m->rejected==before_rejected+2);
    puts("PASS separate and shared keyboard/pointer IDs, truncated and unknown reports, single rearm");
    s->cls=USB_STORAGE;
    assert(s->ready&&s->keyboard.due);
    m->buttons=panel.buttons=1;
    xtransfer_event(&xc,mouse_trb(m,0),1,s->rx.ep,6,0);
    assert(s->ready&&!s->keyboard.due&&channel_draining(&s->rx.channel));
    assert(!m->buttons&&!panel.buttons);
    puts("PASS independent composite storage, keyboard and pointer readiness");
    retire_branch(&xc,s->port,s->route);
    assert(channel_draining(&s->rx.channel)&&channel_draining(&s->tx.channel));
    assert(!xring(s->host,&s->rx));
    host_deadlines();
    puts("PASS 8000 simulated mouse completions, ring wrap, separate keyboard DMA, rate and disconnect");
}
