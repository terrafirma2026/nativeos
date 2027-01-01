// One attach-time selection per receiver. A supported report wins over
// every boot alternate. Never send SET_PROTOCOL to a generic interface.
typedef struct {
    UsbInterface key,mouse;
    HidKeys keys;
    HidLayout pointer;
} HidBinding;
typedef int (*HidSetup)(void *,UsbSetup);
static unsigned hid_select(HidBinding *b,const UsbConfig *cfg,void *ctx,HidSetup setup,
                           UINT8 *data,const unsigned *retiring){
    enum { DECLARED,GENERIC,BOOT };
    unsigned claimed=0;
    for(unsigned pass=DECLARED;pass<=BOOT;pass++)for(unsigned j=0;j<cfg->count&&claimed!=3;j++){
        UsbInterface f=cfg->hid[j];
        if(*retiring)return 0;
        if((pass==GENERIC)!=!f.protocol||(claimed&f.protocol))continue;
        HidLayout plan;
        unsigned role=f.protocol;
        if(pass!=BOOT){
            if(!f.descriptor||f.descriptor>HID_MAX_DESCRIPTOR)continue;
            zero(data,f.descriptor);
            if(!setup(ctx,(UsbSetup){0x81,6,0x2200,f.number,f.descriptor}))continue;
            if(*retiring)return 0;
            role=hid_parse(&plan,data,f.descriptor,f.bytes)&~claimed;
            if(!role||(f.protocol&&!(role&f.protocol)))continue;
        }
        if(f.protocol&&!setup(ctx,(UsbSetup){0x21,11,pass!=BOOT,f.number,0}))continue;
        claimed|=role;
        if(role&HID_KEYS){
            b->key=f;
            if(pass!=BOOT)b->keys=plan.key;
        }
        if(role&HID_POINTER){
            b->mouse=f;
            if(pass!=BOOT)b->pointer=plan;
        }
    }
    return *retiring?0:claimed;
}
static int xhid_setup(void *ctx,UsbSetup q){return usb_host_setup(ctx,q);}
static int xhid(XSlot *s,const UsbConfig *cfg){
    HidBinding b={0};
    unsigned claimed=hid_select(&b,cfg,s,xhid_setup,s->data,&s->retiring);
    if(!claimed)return 0;
    UsbInterface key=b.key,mouse=b.mouse;
    int shared=mouse.in&&mouse.in==key.in;
    if(!usb_host_pair(s,mouse.in?mouse:key,mouse.in&&!shared?key:(UsbInterface){0},0))return 0;
    s->protocol=claimed;
    if(mouse.in){
        usb_claim(&s->available,mouse.number);
        MouseInput *m=(void *)(s->data+MOUSE_STATE);
        *m=(MouseInput){.layout=b.pointer};
        s->mouse=m;mouse_start(s,mouse);
    }
    if(key.in){
        s->key_plan=b.keys;
        s->in=key.in;s->packet=s->key_plan.bytes?key.bytes:8;s->iface=key.number;s->led_sent=~0u;
        if(!shared){usb_claim(&s->available,key.number);xinput_post(s);}
        xled(s);
    }
    return 1;
}
