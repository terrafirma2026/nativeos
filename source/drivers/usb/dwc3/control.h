// One EP0 exchange. Arm status only on the matching host token, after
// endpoint teardown and reconfiguration have both finished.
static void d3_answer(int n){
    uint8_t *data=d3.page->control;
    const UsbSetup *s=&d3f.setup;
    if(n==USB_CONTROL_DEFER){d3.stage=D3_DEFER;return;}
    if(n<0){d3.stage=D3_REJECT;return;}
    if(d3f.action){
        d3.changing=usb_affected(&d3f,d3.active);
        d3.stop|=d3.changing;
    }else if(!s->type&&s->request==5)
        d3_write(D3_CFG,(d3_read(D3_CFG)&~0x3f8u)|(d3f.port.address<<3));
    if(s->length&&(s->type&128)){
        unsigned bytes=n>s->length?s->length:n;
        if(bytes>sizeof d3.page->control){d3.stage=D3_REJECT;return;}
        if(d3f.reply!=data)memcpy(data,d3f.reply,bytes);
        if(d3f.other&&bytes>=2)data[1]=7;
        d3.zlp=bytes&&bytes<s->length&&!(bytes&(d3.mps-1));
        d3.stage=D3_DATA;d3.dir=1;d3.length=bytes;
    }else d3.stage=D3_WAIT;
}
static void d3_request(void){d3_answer(usb_request(&d3f,d3.page->control));}
static void d3_deferred(UsbDevicePort *p,const uint8_t *data,int n){
    if(d3.phase!=D3_LIVE||d3.stage!=D3_DEFER)return;
    if(n>p->caps.max_control)n=-1;
    if(n>0)memcpy(d3.page->control,data,n);
    d3_answer(n);d3.kick=1;
}
static void d3_control_done(unsigned n,unsigned residue){
    if(d3.stage==D3_SETUP){
        int out=usb_decode_setup(&d3f,d3.page->control);
        d3.zlp=0;
        if(residue||out<0)d3.stage=D3_REJECT;
        else if(out){
            d3.stage=D3_DATA;d3.dir=0;d3.length=(out+d3.mps-1)&~(d3.mps-1);
        }else d3_request();
    }else if(d3.stage==D3_DATA){
        if(residue>d3.length||d3.length-residue!=(n?d3.length:d3f.setup.length))d3.stage=D3_REJECT;
        else if(!n)d3_request();
        else d3.stage=D3_WAIT;
    }else if(d3.stage==D3_STATUS2||d3.stage==D3_STATUS3){
        if(d3f.test)d3_write(D3_CTL,d3_read(D3_CTL)|(d3f.test<<1));
        d3.stage=D3_SETUP;
    }else d3_stop(1);
}
static void d3_close(unsigned bits){
    d3.active&=~bits;
    for(;bits;bits&=bits-1){
        unsigned i=__builtin_ctz(bits);
        d3.enabled&=~(1u<<d3_phys(i));
        d3f.ep[i]=(UsbDeviceEndpoint){.data=d3f.ep[i].data};
    }
    d3_write(D3_ENABLE,d3.enabled);
}
static void d3_apply(void){
    unsigned x=d3f.setup.index,v=d3f.setup.value,action=d3f.action;
    if(!d3.applying){
        d3.applying=1;
        if(action==USB_APPLY_HALT){
            if(d3f.setup.request==3)d3.halt|=d3.changing;
            else d3.halt&=~d3.changing;
            d3.stall|=d3.changing;
            return;
        }
        d3_close(d3.changing);
        if(action==USB_APPLY_CONFIG)memset(d3f.endpoints,0,sizeof d3f.endpoints);
        d3.opening=usb_select(&d3f);
        d3.changing|=d3.opening;
        if(action==USB_APPLY_CONFIG){
            d3.resources=0;
            d3_command(0,D3_NEW|(2u<<16),0,0);return;
        }
    }
    if(d3.opening){
        unsigned i=__builtin_ctz(d3.opening),bit=1u<<i,n=d3_phys(i);
        if(!d3.allocating){
            d3.allocating=1;d3_config_ep(n);return;
        }
        d3.allocating=0;d3.opening&=~bit;
        d3.enabled|=1u<<n;
        if(!(d3.resources&bit)){
            d3.resources|=bit;d3_command(n,D3_RESOURCE,1,0);
        }
        return;
    }
    if(action!=USB_APPLY_HALT){
        d3_write(D3_ENABLE,d3.enabled);
        for(unsigned i=0;i<16;i++)d3.active|=d3f.endpoints[i];
    }
    d3f.action=d3.changing=d3.applying=0;
    if(action==USB_APPLY_CONFIG)usb_notify(&d3f,USB_DEV_CONFIG,v,0);
    if(action==USB_APPLY_ALT)usb_notify(&d3f,USB_DEV_INTERFACE,x,v);
}
