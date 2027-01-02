// Two isolated x86 guests boot the same image. PCI placement selects the role.
#include "fixture.h"
#include "drivers/usb/routes.h"
static const unsigned sizes[]={9,58,64};
static uint8_t pattern[64];
static unsigned sim_echo,sim_sent,sim_round;
static void sim_exchange(UsbBinding *b){
    sim_echo=0;
    if(!usb_class_submit(b,129,64,1,0)||!usb_class_submit(b,1,sizes[sim_round],2,pattern))
        stop("FAIL bulk admission");
}
static void sim_mark(const char *s){
    while(*s)__asm__ volatile("outb %0,$0xe9"::"a"(*s++));
}
static void sim_host(UsbClass *c,unsigned event){
    UsbBinding *b=c->bound;
    if(event==USB_CLASS_ATTACH){
        if(c->id==0xee03cafe&&!usb_class_submit(b,130,3,20,NULL))stop("FAIL interrupt read");
        if(!usb_class_service(b,USB_CONTROL,(UsbSetup){0x81,6,0x2400,0,48},10,NULL))
            stop("FAIL descriptor submission");
        sim_mark("receiver attached\n");
    }else if(event==USB_CLASS_DONE){
        UsbJob *j=b->completed;
        if(j->tag==20){
            if(j->request.result!=USB_DEV_COMPLETE||j->request.actual!=sizeof sim_motion||
               memcmp(j->request.data,sim_motion,sizeof sim_motion))stop("FAIL interrupt data");
            sim_sent=1;
            return;
        }
        if(j->op==USB_CONTROL){
            if(j->request.result!=USB_DEV_COMPLETE)stop("FAIL EP0 response");
            if(j->tag==10||j->tag==13){
                if(j->request.actual!=14||j->request.data[0]!=14||j->request.data[1]!=36)
                    stop("FAIL descriptor");
                if(j->tag==10){
                    if(!usb_class_service(b,USB_CONTROL,(UsbSetup){0x81,6,0x2400,0,48},13,NULL))
                        stop("FAIL descriptor repeat");
                    return;
                }
                if(!usb_class_service(b,USB_CONTROL,(UsbSetup){0x41,0x51,7,0,13},11,pattern))
                    stop("FAIL EP0 write");
            }else if(j->tag==11){
                if(!usb_class_service(b,USB_CONTROL,(UsbSetup){0xc1,0x52,7,0,32},12,NULL))
                    stop("FAIL EP0 read");
            }else{
                if(j->request.actual!=13)stop("FAIL EP0 short reply");
                for(unsigned i=0;i<13;i++)if(j->request.data[i]!=pattern[12-i])stop("FAIL EP0 data");
                sim_mark("PASS source descriptor and EP0 OUT/IN\n");
                sim_exchange(b);
            }
            return;
        }
        if(j->request.result!=USB_DEV_COMPLETE||j->request.actual!=sizes[sim_round]||
           (j->tag==1&&memcmp(j->request.data,pattern,sizes[sim_round])))stop("FAIL echo");
        sim_echo|=j->tag;
        if(sim_echo==3&&++sim_round<3)sim_exchange(b);
    }
}
static UsbRoutes sim_routes;
static unsigned iso_returned;
static void sim_interval(UsbRelay *r,enum UsbDeviceEvent event,unsigned n){
    (void)r;
    if(event!=USB_DEV_COMPLETE||n!=37)stop("FAIL ISO interval");
    iso_returned=1;
}
static UsbClass source;
static UsbDevicePort *selected;
static int sim_control(void *ctx,const UsbSetup *q,uint8_t *data,unsigned cap){
    (void)ctx;
    return usb_routes_control(&sim_routes,&source,selected,*q,data,cap);
}
static void sim_source(UsbClass *c,unsigned event){
    usb_routes_host(&sim_routes,c,event);
}
static void sim_return(UsbRoute *r,unsigned n){
    if(r->target==129){
        if(sim_round>=3||n!=sizes[sim_round++])stop("FAIL relay");
        if(sim_round==3)sim_mark("three echoes completed\n");
    }else if(r->target==130){
        if(n!=sizeof sim_motion)stop("FAIL interrupt");
        sim_sent=1;
    }
}
static void sim_change(void *ctx,enum UsbDeviceEvent e,unsigned key,unsigned value){
    (void)ctx;(void)key;(void)value;
    usb_routes_device(&sim_routes,e);
}
static void sim_test(void){
    static UsbClass listener={.id=0xee02cafe,.event=sim_host};
    static UsbClass vendor={.id=0xee03cafe,.event=sim_host};
    source=(UsbClass){.id=0xee03cafe,.event=sim_source};
    static UsbRoute map[3];
    static uint8_t arena[192] __attribute__((aligned(64)));
    static const UsbDescriptor tree={sim_config,sizeof sim_config};
    UsbDeviceProfile profile={.device=sim_device,.full=&tree,.count=1,.arena=arena,.bytes=sizeof arena,
                              .event=sim_change,.control=sim_control};
    UINT64 limit=ticks()+30*hz;
    for(unsigned i=0;i<64;i++)pattern[i]=i*31;
    if(xhost_count!=1)stop("FAIL xHCI count");
    unsigned receiver=xhosts[0].dev->key==0x80003000;
    sim_mark(receiver?"receiver boot\n":"controller boot\n");
    if(!usb_class_register(receiver?&listener:&source))stop("FAIL register");
    if(receiver&&!usb_class_register(&vendor))stop("FAIL vendor register");
    int phase=0;
    for(;;){
        engine_dispatch();
        if(ticks()>=limit)stop("FAIL timeout");
        if(receiver){
            if(sim_sent&&sim_echo==3)stop("PASS RECEIVER vendor echo + interrupt");
            XSlot *s=listener.bound?listener.bound->owner:0;
            if(s&&s->mouse&&s->mouse->reports&&sim_echo==3){
                if(s->mouse->rejected||memcmp(s->data,sim_motion,sizeof sim_motion))stop("FAIL mouse bytes");
                stop("PASS RECEIVER echo + HID 00 03 FE");
            }
        }else{
            UsbDevicePort *p=usb_device_port();
            if(!phase&&p&&source.bound){
                selected=p;
                if(usb_class_owns(source.bound,1)){
                    static const UsbDescriptor direct={sim_vendor_config,sizeof sim_vendor_config};
                    profile.device=sim_vendor;profile.full=&direct;
                }
                sim_mark("controller registered\n");
                if(p->caps.in!=6||p->caps.out!=2||p->caps.high_speed||!p->configure(p,&profile)||!p->connect(p,1))
                    stop("FAIL profile");
                phase=1;
            }else if(phase==1&&(!p||!source.bound))stop("FAIL unplug during setup");
            else if(phase==1&&p->configured&&!source.bound->pending){
                sim_routes.complete=sim_return;
                unsigned count=usb_routes_match(source.bound,0,p,map,3);
                if(count!=3||!usb_routes_start(&sim_routes,&source,p,map,count))stop("FAIL map");
                sim_mark("remote configured, three source routes active\n");phase=2;
            }else if(phase==2&&sim_sent&&sim_round==3){
                sim_mark("report completed\n");phase=3;
            }else if(phase==3&&usb_routes_idle(&sim_routes)){
                if(source.bound)stop("FAIL source still bound");
                if(p){
                    if(!p->connect(p,0))stop("FAIL disconnect");
                    phase=4;
                }else{
                    if(usb_device_live(&map[2].relay.to))stop("FAIL stale pipe");
                    stop("PASS CONTROLLER controller unplug + stale pipe rejection");
                }
            }else if(phase==4&&p&&!p->connected){
                if(usb_device_live(&map[2].relay.to))stop("FAIL stale source");
                static const UsbDescriptor iso={sim_iso,sizeof sim_iso};
                profile.full=&iso;profile.control=NULL;
                if(!p->configure(p,&profile)||!p->connect(p,1))stop("FAIL ISO profile");
                sim_mark("source unplug + peripheral disconnected, ISO profile armed\n");phase=5;
            }else if(phase==5&&p&&p->configured){
                if(p->endpoint(p,1))stop("FAIL ISO default");
                sim_mark("ISO alternate ready\n");phase=6;
            }else if(phase==6&&p&&p->endpoint(p,1)){
                static UsbRelay stream;
                if(!usb_relay_start(&stream,usb_device_pipe(p,1),usb_device_pipe(p,129),sim_interval))
                    stop("FAIL ISO route");
                sim_mark("ISO route active\n");phase=7;
            }else if(phase==7&&iso_returned){
                if(!p->connect(p,0))stop("FAIL ISO disconnect");
                phase=8;
            }else if(phase==8&&p&&!p->connected){
                stop("PASS CONTROLLER source unplug + peripheral disconnected + ISO interval");
            }else if(phase==2&&!sim_routes.source)stop("FAIL route stopped");
        }
        engine_wait(limit,0);
    }
}
