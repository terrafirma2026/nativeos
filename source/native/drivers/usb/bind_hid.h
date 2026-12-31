// One attach-time selection per receiver. A supported report wins over
// every boot alternate. Never send SET_PROTOCOL to a generic interface.
static int xhid(XSlot *s,const UsbConfig *cfg){
    UsbInterface key={0},mouse={0};
    MouseInput *m=(void *)(s->data+MOUSE_STATE);
    zero((UINT8*)m,sizeof(*m));
    enum { DECLARED,GENERIC,BOOT };
    unsigned claimed=0;
    for(unsigned pass=DECLARED;pass<=BOOT;pass++)for(unsigned j=0;j<cfg->count&&(!mouse.in||!key.in);j++){
        UsbInterface f=cfg->hid[j];
        if(s->retiring)return 0;
        if((pass==GENERIC)!=(!f.protocol))continue;
        if((claimed&f.protocol)||(key.in&&(f.number==key.number||f.in==key.in))||
           (mouse.in&&(f.number==mouse.number||f.in==mouse.in)))continue;
        unsigned role=f.protocol;
        HidLayout plan;
        if(pass!=BOOT){
            if(!f.descriptor||f.descriptor>HID_MAX_DESCRIPTOR)continue;
            zero(s->data,f.descriptor);
            if(!usb_host_setup(s,(UsbSetup){0x81,6,0x2200,f.number,f.descriptor})||s->retiring)continue;
            unsigned parsed=hid_parse(&plan,s->data,f.descriptor,f.bytes);
            role=role&&!(parsed&role)?0:parsed&~claimed;
            if(!role)continue;
        }
        if(f.protocol&&!usb_host_setup(s,(UsbSetup){0x21,11,pass!=BOOT,f.number,0}))continue;
        claimed|=role;
        if(role&HID_KEYS){
            key=f;
            s->key_plan=pass==BOOT?(HidKeys){0}:plan.key;
        }
        if(role&HID_POINTER){
            mouse=f;
            if(pass!=BOOT)m->layout=plan;
        }
    }
    int shared=mouse.in&&mouse.in==key.in;
    if(!usb_host_pair(s,mouse.in?mouse:key,mouse.in&&!shared?key:(UsbInterface){0},0))return 0;
    if(key.in)usb_claim(&s->available,key.number);
    if(mouse.in)usb_claim(&s->available,mouse.number);
    s->protocol=claimed;
    if(mouse.in){s->mouse=m;mouse_start(s,mouse);}
    if(key.in){
        s->in=key.in;s->packet=s->key_plan.bytes?key.bytes:8;s->iface=key.number;s->led_sent=~0u;
        if(!shared)xinput_post(s);
        xled(s);
    }
    return 1;
}
