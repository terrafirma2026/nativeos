// Reuse the HID slot's existing page once control transfers finish.
// 0..1023 mouse DMA, 1024..2047 keyboard DMA, 2048..3071 CPU state,
// 3072..3073 keyboard LED. Never post the same buffer twice concurrently.
enum { MOUSE_QUEUE=8, KEY_DATA=1024, MOUSE_STATE=2048 };
struct MouseInput {
    HidLayout layout;
    UINT64 posted[MOUSE_QUEUE],sample;
    unsigned depth,packet,endpoint,interval_us,buttons;
    unsigned reports,previous,rate,rejected,wake_held;
};
_Static_assert(sizeof(MouseInput)<=3072-MOUSE_STATE,"HID page overlap");
static void desktop_mouse(int,int,int,int);
static void mouse_post(XSlot *s,unsigned i){
    MouseInput *m=s->mouse;
    if(m->posted[i]||s->retiring)return;
    UINT8 *data=s->data+i*m->packet;
    m->posted[i]=usb_host_post(&s->rx,USB_PIPE_INTERRUPT,1,data,m->packet,0);
}
static void mouse_start(XSlot *s,UsbInterface ep){
    MouseInput *m=s->mouse;
    m->packet=ep.bytes;m->endpoint=ep.in;
    m->interval_us=125u<<ep.interval;
    m->depth=1;
    if(ep.interval<=3)while(m->depth<MOUSE_QUEUE&&(m->depth+1)*m->packet<=KEY_DATA)m->depth++;
    m->sample=ticks();
    for(unsigned j=0;j<m->depth;j++)mouse_post(s,j);
    xkick(s,m->endpoint);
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
    for(unsigned i=0;i<m->depth;i++){
        if(ptr!=m->posted[i])continue;
        if(!channel_retire(&s->rx.channel,channel_ticket(&s->rx.channel)))return;
        m->posted[i]=0;
        int got=usb_host_actual(result,left,m->packet,1);
        if(got<0){
            xcancel(&s->rx);s->ready=0;s->diag=result;return;
        }
        const UINT8 *p=s->data+i*m->packet;
        HidMotion motion={.buttons=m->buttons};
        int ok=0;
        if(m->layout.count)ok=hid_decode(&m->layout,p,got,&motion);
        else if(got>=3){
            motion=(HidMotion){(int8_t)p[1],(int8_t)p[2],0,p[0]&7};ok=1;
        }
        // A combined receiver owns a single ring. Decode before reposting
        // its buffer, even when the current ID carries only a key report.
        int key=s->in==m->endpoint&&xkey(s,p,got);
        mouse_post(s,i);xkick(s,m->endpoint);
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
        return;
    }
}
