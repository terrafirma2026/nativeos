static int xkey(XSlot *s,const UINT8 *data,unsigned n){
    const UINT8 *report=hid_keyboard(&s->key_plan,data,n);
    if(!report)return 0;
    s->keys+=keyboard_report(&s->keyboard,report,ticks(),hz);
    desktop_keys_changed();
    repeat_hint(s->keyboard.due);
    return 1;
}
// Reuse the HID slot's existing page once control transfers finish.
// 0..1023 mouse DMA, 1024..2047 keyboard DMA, 2048..3071 CPU state,
// 3072..3073 keyboard LED. Never post the same buffer twice concurrently.
enum { MOUSE_QUEUE=8, KEY_DATA=1024, MOUSE_STATE=2048 };
struct MouseInput {
    HidLayout layout;
    XStream stream;
    UINT64 sample;
    unsigned depth,interval_us,buttons;
    unsigned reports,previous,rate,rejected,wake_held;
};
_Static_assert(sizeof(MouseInput)<=3072-MOUSE_STATE,"HID page overlap");
static void desktop_mouse(int,int,int,int);
static void mouse_post(XSlot *s,unsigned i){
    MouseInput *m=s->mouse;
    unsigned bytes=s->rx.payload;
    usb_stream_post(&s->rx,&m->stream,i,s->data+i*bytes,bytes);
}
static void mouse_start(XSlot *s,UsbInterface ep){
    MouseInput *m=s->mouse;
    m->interval_us=125u<<ep.interval;
    m->depth=ep.interval<=3?KEY_DATA/ep.bytes:1;
    if(m->depth>MOUSE_QUEUE)m->depth=MOUSE_QUEUE;
    m->sample=ticks();
    for(unsigned j=0;j<m->depth;j++)mouse_post(s,j);
    xkick(s,s->rx.ep);
}
static void mouse_rates(UINT64 now){
    for(unsigned j=0;j<xhost_count;j++)for(unsigned i=0;i<xhosts[j].used;i++){
        XSlot *s=xhosts[j].slots_used[i];
        if(!s)continue;
        MouseInput *m=s->mouse;
        if(!m||!s->ready||s->retiring||now-m->sample<hz)continue;
        UINT64 elapsed=now-m->sample;
        m->rate=((UINT64)(m->reports-m->previous)*hz+elapsed/2)/elapsed;
        m->previous=m->reports;m->sample=now;
    }
}
static void mouse_input(XSlot *s,UINT64 ptr,unsigned result,unsigned left){
    MouseInput *m=s->mouse;
    int i=usb_stream_retire(&s->rx,&m->stream,ptr);
    if(i<0)return;
    unsigned bytes=s->rx.payload;
    int got=usb_host_actual(result,left,bytes,1);
    if(got<0){
        xcancel(&s->rx);s->ready=0;s->diag=result;return;
    }
    const UINT8 *p=s->data+i*bytes;
    HidMotion motion={.buttons=m->buttons};
    int ok=0;
    if(m->layout.count)ok=hid_decode(&m->layout,p,got,&motion);
    else if(got>=3){
        motion=(HidMotion){(int8_t)p[1],(int8_t)p[2],0,p[0]&7};ok=1;
    }
    // A combined receiver owns a single ring. Decode before reposting
    // its buffer, even when the current ID carries only a key report.
    int key=s->in==s->rx.ep&&xkey(s,p,got);
    mouse_post(s,i);xkick(s,s->rx.ep);
    if(!ok){if(!key)m->rejected++;return;}
    m->reports++;
    if(!motion.x&&!motion.y&&!motion.wheel&&motion.buttons==m->buttons)return;
    m->buttons=motion.buttons;
#ifdef NATIVE_SAVER_H
    if(m->wake_held||saver_input()){
        m->wake_held=!!m->buttons;
        return;
    }
#endif
    if(!panel.pointer)output_center(&panel.mx,&panel.my);
    panel.pointer=1;
    // Scale relative motion before clipping and monitor transitions.
    int speed=1+panel.pointer_step;
    output_move(&panel.mx,&panel.my,motion.x*speed,motion.y*speed);
    panel.buttons=m->buttons;
    desktop_mouse(panel.mx,panel.my,panel.buttons,motion.wheel);
}
static void xinput_post(XSlot *s){
    XRing *ring=s->mouse?&s->tx:&s->rx;
    if(s->retiring||s->key_pending||channel_busy(&ring->channel))return;
    s->key_pending=usb_host_post(ring,s->data+KEY_DATA,s->packet,0);
    if(s->key_pending)xkick(s,s->in);
}
// Asynchronous HID SET_REPORT. Keep OUT data separate from interrupt IN.
static unsigned lock_leds=1;
static void xled(XSlot *s){
    if(s->led_pending||s->led_sent==lock_leds||s->retiring||s->cls!=USB_HID||!(s->protocol&1)||
       channel_busy(&s->ep0.channel))return;
    if(s->key_plan.bytes&&!s->key_plan.led)return;
    unsigned id=s->key_plan.led_id;
    UINT8 *out=s->data+3072;
    if(id)out[0]=id;
    out[!!id]=lock_leds;s->led_sent=lock_leds;
    s->led_pending=xcontrol_post(s,0x921,0x200|id,s->iface,out,1+!!id);
    UINT64 due=s->ep0.channel.end;
    if(s->led_pending&&(!s->host->due||tick_before(due,s->host->due)))s->host->due=due;
}
static void ui_locks(unsigned locks){
    lock_leds=locks;
    for(unsigned j=0;j<xhost_count;j++){
        XHost *hc=xhosts+j;
        for(unsigned i=0;i<hc->used;i++)if(hc->slots_used[i]&&hc->slots_used[i]->ready)xled(hc->slots_used[i]);
    }
}
static void hid_event(XSlot *s,UINT64 ptr,unsigned ep,unsigned result,unsigned left){
    if(ep==1){
        if(!s->led_pending||(ptr!=s->led_pending&&!xcontrol_fault(&s->ep0,ptr,result)))return;
        if(result!=1)xcancel(&s->ep0);
        s->led_pending=0;
        if(channel_retire(&s->ep0.channel,channel_ticket(&s->ep0.channel)))xled(s);
        return;
    }
    if(s->mouse&&ep==s->rx.ep){
        if(s->ready)mouse_input(s,ptr,result,left);
        return;
    }
    if(s->key_pending!=ptr||ep!=s->in)return;
    EngineChannel *c=s->mouse?&s->tx.channel:&s->rx.channel;
    if(!channel_retire(c,channel_ticket(c)))return;
    s->key_pending=0;
    int got=usb_host_actual(result,left,s->packet,1);
    if(got<0){s->ready=0;s->diag=result;return;}
    xkey(s,s->data+KEY_DATA,got);
    xinput_post(s);
}
