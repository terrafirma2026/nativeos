// Two isolated x86 guests boot the same image. PCI placement selects the role.
#include "fixture.h"
#include "drivers/usb/device/relay.h"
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
        sim_exchange(b);
        sim_mark("receiver attached\n");
    }else if(event==USB_CLASS_DONE){
        UsbJob *j=b->completed;
        if(j->request.result!=USB_DEV_COMPLETE||j->request.actual!=sizes[sim_round]||
           (j->tag==1&&memcmp(j->request.data,pattern,sizes[sim_round])))stop("FAIL echo");
        sim_echo|=j->tag;
        if(sim_echo==3&&++sim_round<3)sim_exchange(b);
    }
}
static void sim_return(UsbRelay *link,enum UsbDeviceEvent event,unsigned n){
    (void)link;
    if(event!=USB_DEV_COMPLETE||n!=sizes[sim_round])stop("FAIL relay");
    sim_echo=1;
}
static void sim_reported(UsbRelay *r,enum UsbDeviceEvent event,unsigned n){
    (void)r;
    if(event!=USB_DEV_COMPLETE||n!=sizeof sim_motion)stop("FAIL report completion");
    sim_sent=1;
}
static void sim_test(void){
    static UsbClass listener={.id=0xee02cafe,.event=sim_host};
    static UsbRelay route,move;
    static uint8_t arena[192] __attribute__((aligned(64)));
    static const UsbDescriptor tree={sim_config,sizeof sim_config};
    UsbDeviceProfile profile={.device=sim_device,.full=&tree,.count=1,.arena=arena,.bytes=sizeof arena};
    UINT64 limit=ticks()+30*hz;
    for(unsigned i=0;i<64;i++)pattern[i]=i*31;
    if(xhost_count!=1)stop("FAIL xHCI count");
    unsigned receiver=xhosts[0].dev->key==0x80003000;
    sim_mark(receiver?"receiver boot\n":"controller boot\n");
    if(receiver&&!usb_class_register(&listener))stop("FAIL register");
    int phase=0;
    for(;;){
        engine_dispatch();
        if(ticks()>=limit)stop("FAIL timeout");
        if(receiver){
            XSlot *s=listener.bound?listener.bound->owner:0;
            if(s&&s->mouse&&s->mouse->reports&&sim_echo==3){
                if(s->mouse->rejected||memcmp(s->data,sim_motion,sizeof sim_motion))stop("FAIL mouse bytes");
                stop("PASS RECEIVER echo + HID 00 03 FE");
            }
        }else{
            UsbDevicePort *p=usb_device_port();
            if(!phase&&p){
                sim_mark("controller registered\n");
                if(p->caps.in!=6||p->caps.out!=2||p->caps.high_speed||!p->configure(p,&profile)||!p->connect(p,1))
                    stop("FAIL profile");
                phase=1;
            }else if(p&&p->configured&&(phase==1||(phase==2&&sim_echo))){
                if(phase==1)sim_mark("remote configured\n");
                else sim_round++;
                sim_echo=0;
                if(sim_round<3){
                    if(!usb_relay_start(&route,usb_device_pipe(p,1),usb_device_pipe(p,129),sim_return))
                        stop("FAIL route");
                    phase=2;
                }else{
                    sim_mark("three echoes completed\n");
                    if(!usb_relay_send(&move,usb_device_pipe(p,130),sim_motion,sizeof sim_motion,sim_reported))
                        stop("FAIL input submission");
                    phase=3;
                }
            }else if(phase==3&&sim_sent){
                sim_mark("report completed\n");phase=4;
            }else if(phase==4&&!p){
                if(usb_relay_send(&move,move.to,sim_motion,sizeof sim_motion,sim_reported))
                    stop("FAIL stale pipe");
                stop("PASS CONTROLLER relay + detach + stale pipe rejection");
            }
        }
        engine_wait(limit,0);
    }
}
