// Reuse the HID slot's existing page once control transfers finish.
// 0..1023 mouse DMA, 1024..2047 keyboard DMA, 2048..3071 CPU state,
// 3072..3073 keyboard LED. Never post the same buffer twice concurrently.
enum { MOUSE_QUEUE=8, KEY_DATA=1024, MOUSE_STATE=2048, LED_DATA=3072 };
struct MouseInput {
    HidLayout layout;
    XStream stream;
    UINT64 sample;
    unsigned interval_us,reports,previous,rate,rejected;
    UINT16 buttons;
    UINT8 depth,wake_held;
};
_Static_assert(sizeof(MouseInput)<=LED_DATA-MOUSE_STATE&&HID_BUTTONS<=16,"HID page overlap");
#include "input.h"
static int mouse_post(XSlot *s,unsigned i){
    MouseInput *m=s->mouse;
    unsigned bytes=s->rx.payload;
    return usb_stream_post(&s->rx,&m->stream,i,s->data+i*bytes,bytes);
}
static void mouse_start(XSlot *s,UsbInterface ep){
    MouseInput *m=s->mouse;
    m->interval_us=125u<<ep.interval;
    unsigned depth=ep.interval<=3?KEY_DATA/ep.bytes:1;
    m->sample=ticks();
    for(unsigned j=0;j<depth&&j<MOUSE_QUEUE;j++){
        if(!mouse_post(s,j))break;
        m->depth=j+1;
    }
    if(m->depth)xkick(s,s->rx.ep);
}
static void mouse_rates(UINT64 now){
    for(unsigned j=0;j<xhost_count;j++)for(unsigned i=0;i<xhosts[j].used;i++){
        XSlot *s=xhosts[j].slots_used[i];
        if(!s)continue;
        MouseInput *m=s->mouse;
        if(!m||s->retiring||now-m->sample<hz)continue;
        UINT64 elapsed=now-m->sample;
        m->rate=((UINT64)(m->reports-m->previous)*hz+elapsed/2)/elapsed;
        m->previous=m->reports;m->sample=now;
    }
}
static void xinput_post(XSlot *s){
    XRing *ring=s->mouse?&s->tx:&s->rx;
    if(s->retiring||ring->ep!=s->in||s->key_pending||channel_busy(&ring->channel))return;
    s->key_pending=usb_host_post(ring,s->data+KEY_DATA,s->packet,0);
    if(s->key_pending)xkick(s,s->in);
}
// Asynchronous HID SET_REPORT. Keep OUT data separate from interrupt IN.
static unsigned lock_leds=LOCK_NUM;
static void xled(XSlot *s){
    if(s->led_pending||s->led_sent==lock_leds||s->retiring||io_locked(&s->serial)||!(s->protocol&HID_KEYS)||
       channel_busy(&s->ep0.channel))return;
    if(s->key_plan.bytes&&!s->key_plan.led)return;
    unsigned id=s->key_plan.led_id;
    UINT8 *out=s->data+LED_DATA;
    if(id)out[0]=id;
    out[!!id]=lock_leds;
    s->led_pending=xcontrol_post(s,0x921,0x200|id,s->iface,out,1+!!id);
    if(!s->led_pending)return;
    s->led_sent=lock_leds;
    UINT64 due=s->ep0.channel.end;
    if(!s->host->due||tick_before(due,s->host->due))xdeadline(s->host,due);
}
static void ui_locks(unsigned locks){
    lock_leds=locks;
    for(unsigned j=0;j<xhost_count;j++){
        XHost *hc=xhosts+j;
        for(unsigned i=0;i<hc->used;i++)if(hc->slots_used[i])xled(hc->slots_used[i]);
    }
}
static void hid_event(XSlot *s,UINT64 ptr,unsigned ep,unsigned result,unsigned left){
    if(ep==1){
        if(!s->led_pending||(ptr!=s->led_pending&&!xcontrol_fault(&s->ep0,ptr,result)))return;
        if(result!=1)xcancel(&s->ep0);
        s->led_pending=0;
        if(s->class_due)xdeadline(s->host,1);
        if(channel_retire(&s->ep0.channel,channel_ticket(&s->ep0.channel)))xled(s);
        return;
    }
    MouseInput *m=ep==s->rx.ep?s->mouse:NULL;
    int slice=0;
    unsigned bytes=s->packet,offset=KEY_DATA;
    if(m){
        // This pipe can be active while a sibling card reader has no media.
        slice=usb_stream_retire(&s->rx,&m->stream,ptr);
        if(slice<0)return;
        bytes=s->rx.payload;offset=slice*bytes;
    }else{
        if(ep!=s->in||ptr!=s->key_pending)return;
        EngineChannel *c=s->mouse?&s->tx.channel:&s->rx.channel;
        if(!channel_retire(c,channel_ticket(c)))return;
        s->key_pending=0;
    }
    int got=usb_host_actual(result,left,bytes,1);
    if(got<0){
        if(m){
            xcancel(&s->rx);
            if(m->buttons){
                m->buttons=panel.buttons=0;
                desktop_mouse(panel.mx,panel.my,0,0);
            }
        }
        if(ep==s->in){s->keyboard=(BootKeyboard){0};desktop_keys_changed();}
        if(s->cls==USB_HID)s->ready=0;
        s->diag=result;
        return;
    }
    // Shared receivers can deliver both roles in one report. Read all fields
    // before handing the single DMA slice back to its endpoint.
    const UINT8 *p=s->data+offset;
    HidMotion motion;
    int pointer=m&&mouse_decode(m,p,got,&motion);
    int key=ep==s->in&&keyboard_input(&s->keyboard,&s->key_plan,&s->keys,p,got);
    if(!m){xinput_post(s);return;}
    if(mouse_post(s,slice))xkick(s,ep);
    if(pointer)mouse_apply(m,motion);
    else if(!key)m->rejected++;
}
