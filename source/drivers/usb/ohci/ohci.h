// OpenHCI 1.0. The hardware walks the periodic schedule. Only a port
// change, completion or controller error interrupts the foreground.
enum { OH_PORTS=15, OH_DONE=2, OH_ERROR=16, OH_ROOT=64, OH_MASTER=1u<<31,
       OH_IN=1<<20, OH_OUT=1<<19, OH_ROUND=1<<18,
       OH_DATA0=2<<24, OH_DATA1=3<<24, OH_LAST=0xf0000000, OH_MORE=0xf0e00000 };
typedef struct {uint32_t flags,tail,head,next;} OhEd;
typedef struct {uint32_t flags,start,next,end;} OhTd;
typedef struct {OhEd ed;OhTd td[2];uint8_t data[64];} OhPipe;
typedef struct {
    uint32_t periodic[32],frame,done,reserved[30];
    OhEd control;
    OhTd td[4];
    UsbSetup setup;
    uint32_t pad[2];
    OhPipe pipe[OH_PORTS*2];
} OhDma;
_Static_assert(sizeof(OhDma)<=4096&&__builtin_offsetof(OhDma,control)==256&&
               __builtin_offsetof(OhDma,pipe)%16==0,"OHCI DMA layout");
typedef struct {
    EngineChannel channel;
    unsigned bytes,interval,role,index;
} OhInput;
typedef struct {
    MouseInput mouse;
    BootKeyboard keyboard;
    HidKeys keys;
    unsigned reports,iface,led,roles,ep0;
    uint16_t vid,pid;
    OhInput input[2];
} OhHid;
_Static_assert(sizeof(OhHid)<=4096,"OHCI input state");
typedef struct {
    IoTask task;
    EngineChannel control;
    volatile uint32_t *reg;
    OhDma *dma;
    uint8_t *data;
    OhHid *hid[OH_PORTS];
    unsigned ports,slot,irq,running,changed,leds,current,retiring,ep0;
    int status;
} OhHost;
static OhHost ohci[OHCI_BUSES];
static volatile unsigned ohci_pending;
static uint32_t oh_addr(const void *p){return (uintptr_t)p;}
static void oh_wake(OhHost *h){
    __atomic_fetch_or(&ohci_pending,1u<<(h-ohci),__ATOMIC_RELEASE);
}
int ohci_irq(unsigned id){
    for(unsigned i=0;i<ohci_count;i++){
        OhHost *h=ohci+i;
        if(h->irq==id&&h->running){
            h->reg[5]=OH_MASTER;
            oh_wake(h);
            return 1;
        }
    }
    return 0;
}
static void oh_release(OhHid *s){
    if(!s||!s->roles)return;
    s->roles=0;
    usb_log("OHCI detached\n");
    s->keyboard=(BootKeyboard){0};
    desktop_keys_changed();
    if(s->mouse.buttons){
        s->mouse.buttons=panel.buttons=0;
        desktop_mouse(panel.mx,panel.my,0,0);
    }
    usb_changed();
}
static void oh_halt(OhHost *h){
    if(!h->running)return;
    h->reg[5]=~0u;
    h->reg[1]=0;
    h->reg[2]=1;
    ohci_route(h->irq,0);
    h->running=0;
    h->retiring=1;
    h->status=IO_FAILED;
    channel_cancel(&h->control,channel_ticket(&h->control));
    // Keep the DMA pages pinned even when the bus stops responding.
    for(unsigned p=0;p<h->ports;p++)oh_release(h->hid[p]);
    io_again=1;
}
static void ohci_stop(void){
    for(unsigned i=0;i<ohci_count;i++)oh_halt(ohci+i);
}
static int oh_wait(void *ctx,Engine *turn){
    OhHost *h=ctx;
    if(h->status)return h->status;
    if(channel_expired(&h->control,turn->now))return IO_TIMEOUT;
    channel_due(&h->control,turn);
    return IO_PENDING;
}
static OhTd oh_td(unsigned flags,void *p,unsigned len,OhTd *next){
    uint32_t a=len?oh_addr(p):0;
    return (OhTd){flags,a,oh_addr(next),len?a+len-1:0};
}
static int oh_control(void *ctx,UsbSetup q){
    OhHost *h=ctx;
    if(!h->running||h->retiring||q.length>4096)return 0;
    OhDma *d=h->dma;
    unsigned ticket=channel_begin(&h->control,ticks()+ticks_ms(500));
    if(!ticket)return 0;
    d->setup=q;
    unsigned in=q.type&128;
    d->td[0]=oh_td(OH_MORE|OH_DATA0,&d->setup,8,d->td+(q.length?1:2));
    if(q.length)d->td[1]=oh_td(OH_MORE|OH_DATA1|(in?OH_IN:OH_OUT),h->data,q.length,d->td+2);
    d->td[2]=oh_td(OH_LAST|OH_DATA1|(in?OH_OUT:OH_IN),NULL,0,d->td+3);
    h->status=0;
    d->control=(OhEd){h->ep0,oh_addr(d->td+3),oh_addr(d->td),0};
    dma_publish32(h->reg+8,oh_addr(&d->control));
    h->reg[2]=2; // ControlListFilled
    int rc=io_await(oh_wait,h,&h->control);
    if(rc==IO_TIMEOUT||!h->status){oh_halt(h);return 0;}
    if(!channel_retire(&h->control,ticket)||rc!=IO_DONE||h->retiring)return 0;
    dma_acquire();
    return !q.length||!d->td[1].start;
}
static void oh_post(OhPipe *p,OhInput *in){
    if(!channel_begin(&in->channel,0))return;
    OhTd *td=p->td+in->index,*tail=p->td+(in->index^1);
    *td=oh_td(OH_LAST|OH_IN|OH_ROUND,p->data,in->bytes,tail);
    dma_publish32(&p->ed.tail,oh_addr(tail));
}
static int oh_input(OhHost *h,unsigned index,OhTd *td){
    OhHid *s=h->hid[index/2];
    OhPipe *p=h->dma->pipe+index;
    if(!s)return 0;
    OhInput *in=s->input+(index&1);
    if(td!=p->td+in->index||!channel_live(&in->channel))return 0;
    channel_retire(&in->channel,channel_ticket(&in->channel));
    if(!s->roles)return 1;
    unsigned n=td->start?td->start-oh_addr(p->data):in->bytes;
    if((td->flags>>28)||n>in->bytes){
        oh_release(s);
        return 1;
    }
    HidMotion motion;
    int move=(in->role&HID_POINTER)&&mouse_decode(&s->mouse,p->data,n,&motion);
    if(in->role&HID_KEYS)keyboard_input(&s->keyboard,&s->keys,&s->reports,p->data,n);
    in->index^=1;
    oh_post(p,in);
    if(move)mouse_apply(&s->mouse,motion);
    return 1;
}
static void ohci_rates(uint64_t now){
    for(unsigned i=0;i<ohci_count;i++)for(unsigned p=0;p<ohci[i].ports;p++){
        OhHid *s=ohci[i].hid[p];
        if(s&&(s->roles&HID_POINTER))mouse_sample(&s->mouse,now);
    }
}
// Only dereference known descriptors. Hardware returns completed TDs in
// reverse order and can combine control and periodic transfers in one IRQ.
static int oh_completed(OhHost *h){
    OhDma *d=h->dma;
    dma_acquire();
    uint32_t addr=d->done&~1u;
    d->done=0;
    unsigned budget=3+2*h->ports;
    while(addr){
        if((addr&15)||!budget--)return 0;
        OhTd *td=(OhTd *)(uintptr_t)addr;
        unsigned offset=addr-oh_addr(d->pipe);
        if(addr-oh_addr(d->td)<3*sizeof(OhTd)){
            if(!channel_live(&h->control))return 0;
            if(td->flags>>28)h->status=IO_FAILED;
            else if(td==d->td+2)h->status=IO_DONE;
        }else if(offset<2*h->ports*sizeof(OhPipe)){
            unsigned index=offset/sizeof(OhPipe);
            if(!oh_input(h,index,td))return 0;
        }else return 0;
        addr=td->next;
    }
    return 1;
}
static void oh_changes(OhHost *h){
    for(unsigned i=0;i<h->ports;i++){
        volatile uint32_t *port=h->reg+21+i;
        unsigned st=*port;
        if(!(st&0x1f0000))continue;
        *port=st&0x1f0000;
        // Disabling an unsupported device can itself raise PESC. Retry
        // only after a real connect change or loss of an active endpoint.
        int active=h->hid[i]&&h->hid[i]->roles;
        if((st&0x90000)||!(st&1)||(active&&(st&0x20000)&&!(st&2))){
            oh_release(h->hid[i]);
            if(h->current==i)h->retiring=1;
            h->changed|=1u<<i;
        }
    }
}
// Build one linked schedule per frame. Longer intervals point to the
// shorter intervals that divide them, so each endpoint needs just one ED.
static void oh_schedule(OhHost *h){
    uint32_t head=0;
    for(unsigned period=1;period<=32;period*=2){
        for(unsigned i=0;i<2*h->ports;i++){
            OhHid *s=h->hid[i/2];
            if(!s||!s->roles||s->input[i&1].interval!=period)continue;
            OhEd *ed=&h->dma->pipe[i].ed;
            ed->next=head;
            head=oh_addr(ed);
        }
        for(unsigned f=period-1;f<32;f+=period)h->dma->periodic[f]=head;
    }
    dma_publish32(h->reg+1,head?0x94:0x90); // Operational, control, optional periodic
}
static int oh_pause(OhHost *h){
    if(!(h->reg[1]&4))return h->running;
    h->reg[1]=0x90;
    unsigned frame=h->reg[15];
    io_delay(ticks_ms(3));
    if(!h->running)return 0;
    if((uint16_t)(h->reg[15]-frame)<2||h->reg[7]){
        oh_halt(h);return 0;
    }
    if(h->reg[3]&OH_DONE){
        if(!oh_completed(h)){oh_halt(h);return 0;}
        dma_publish32(h->reg+3,OH_DONE);
    }
    return 1;
}
static void oh_endpoint(OhHost *h,unsigned j,UsbInterface f,unsigned role){
    unsigned port=h->current;
    OhPipe *p=h->dma->pipe+2*port+j;
    OhInput *in=h->hid[port]->input+j;
    in->role=role;
    in->bytes=f.bytes;
    in->interval=f.interval>=8?32:1u<<(f.interval-3);
    p->ed=(OhEd){(h->ep0&0x207f)|((f.in>>1)<<7)|(2<<11)|(f.bytes<<16),
                 oh_addr(p->td),oh_addr(p->td),0};
    oh_post(p,in);
}
static int oh_identify(OhHost *h,unsigned port,unsigned low){
    uint8_t *a=h->data;
    h->ep0=(low<<13)|(8u<<16);
    if(!oh_control(h,(UsbSetup){128,6,256,0,8})||a[0]!=18||a[1]!=1)return 0;
    unsigned packet=a[7];
    if((packet!=8&&packet!=16&&packet!=32&&packet!=64)||(low&&packet!=8))return 0;
    h->ep0=(low<<13)|(packet<<16);
    if(!oh_control(h,(UsbSetup){0,5,port+1,0,0}))return 0;
    io_delay(ticks_ms(2));
    h->ep0|=port+1;
    if(!oh_control(h,(UsbSetup){128,6,256,0,18})||a[0]!=18||a[1]!=1||a[7]!=packet||
       !a[17])return 0;
    uint16_t vid=usb_word(a+8),pid=usb_word(a+10);
    if(!oh_control(h,(UsbSetup){128,6,512,0,9})||a[0]!=9||a[1]!=2)return 0;
    unsigned n=usb_word(a+2),value=a[5];
    UsbConfig cfg;
    if(!oh_control(h,(UsbSetup){128,6,512,0,n})||!usb_parse_config(&cfg,a,n,low?2:1,0)||
       a[5]!=value||!cfg.count||!oh_control(h,(UsbSetup){0,9,value,0,0}))return 0;
    HidBinding b={0};
    unsigned roles=hid_select(&b,&cfg,h,oh_control,a,&h->retiring);
    if(!roles||!h->running||h->retiring)return 0;
    if(!oh_pause(h))return 0;
    if(h->retiring){oh_schedule(h);return 0;}
    OhHid *s=(void *)(uintptr_t)pages_get(1,0);
    if(!s){oh_schedule(h);return 0;}
    h->hid[port]=s;
    *s=(OhHid){.vid=vid,.pid=pid,.keys=b.keys,.iface=b.key.number,.roles=roles,.led=~0u,.ep0=h->ep0};
    s->mouse.layout=b.pointer;
    s->mouse.sample=ticks();
    if(b.mouse.in)oh_endpoint(h,0,b.mouse,HID_POINTER|(b.mouse.in==b.key.in?HID_KEYS:0));
    if(b.key.in&&b.key.in!=b.mouse.in)oh_endpoint(h,1,b.key,HID_KEYS);
    oh_schedule(h);
    if(roles&HID_POINTER)usb_log("OHCI mouse ready\n");
    if(roles&HID_KEYS){usb_log("OHCI keyboard ready\n");h->leds|=1u<<port;}
    usb_changed();
    return 1;
}
static void oh_connect(OhHost *h,unsigned i){
    volatile uint32_t *port=h->reg+21+i;
    if(h->hid[i]){
        oh_release(h->hid[i]);
        if(!oh_pause(h))return;
        oh_schedule(h);
        // The schedule no longer points at this port. The DMA pool
        // remains with the bus, but the parsed HID state can go away.
        pages_put((uintptr_t)h->hid[i]);
        h->hid[i]=NULL;
    }
    if(!(*port&1)||(*port&8))return;
    io_delay(ticks_ms(100)); // USB connection debounce
    if(!h->running||h->retiring||(*port&0x10009)!=1)return;
    *port=16;
    io_delay(ticks_ms(60)); // root reset and recovery
    if(!h->running||h->retiring||(*port&0x1001b)!=3)return;
    if(!oh_identify(h,i,(*port>>9)&1)&&h->running&&!h->retiring)
        *port=1; // disable unaddressed devices before the next reset
}
static void oh_led(OhHost *h,unsigned i){
    OhHid *s=h->hid[i];
    if(!s||!(s->roles&HID_KEYS)||s->led==lock_leds||(s->keys.bytes&&!s->keys.led))return;
    unsigned id=s->keys.led_id;
    h->data[0]=id;
    h->data[!!id]=s->led=lock_leds;
    h->ep0=s->ep0;
    oh_control(h,(UsbSetup){0x21,9,0x200|id,s->iface,1+!!id});
}
static void ohci_locks(void){
    for(unsigned i=0;i<ohci_count;i++){
        OhHost *h=ohci+i;
        if(!h->running)continue;
        h->leds=(1u<<h->ports)-1;
        oh_wake(h);
    }
}
static void ohci_repeat(uint64_t now){
    for(unsigned i=0;i<ohci_count;i++)for(unsigned p=0;p<ohci[i].ports;p++){
        OhHid *s=ohci[i].hid[p];
        if(!s||!s->keyboard.due)continue;
        keyboard_tick(&s->keyboard,now,hz);
        repeat_hint(s->keyboard.due);
    }
}
static void oh_work(void){
    OhHost *h=executing->work.owner;
    if(!h->running)return;
    if(!h->ports){
        volatile uint32_t *r=h->reg;
        unsigned root=r[18];
        h->ports=root&255;
        if(!h->ports||h->ports>OH_PORTS){h->ports=0;oh_halt(h);return;}
        r[5]=~0u;
        r[1]=0;
        io_delay(ticks_ms(10));
        if(!h->running)return;
        r[2]=1;
        io_delay(ticks_ms(1));
        if(!h->running||(r[2]&1)){oh_halt(h);return;}
        r[5]=~0u;
        r[6]=oh_addr(h->dma);
        r[13]=((r[13]^OH_MASTER)&OH_MASTER)|0x27782edf;
        r[16]=0x2edf*9/10;
        r[3]=~0u;
        dma_publish32(r+1,0x90);
        r[20]=1u<<16;
        for(unsigned i=0;i<h->ports;i++)r[21+i]=256;
        r[4]=OH_MASTER|OH_DONE|OH_ERROR|OH_ROOT;
        io_delay(ticks_ms(2*(root>>24)+2));
        if(!h->running)return;
        // A device present at reset can leave CSC latched with no new IRQ.
        oh_changes(h);
        h->changed=(1u<<h->ports)-1;
        arm_device[h->slot].driver="OHCI";
        usb_log("OHCI online\n");
        usb_changed();
    }
    while(h->running&&(h->changed||h->leds)){
        unsigned *mask=h->changed?&h->changed:&h->leds;
        unsigned i=__builtin_ctz(*mask);
        *mask&=*mask-1;
        h->current=i;
        h->retiring=0;
        if(mask==&h->changed)oh_connect(h,i);
        else oh_led(h,i);
        h->current=OH_PORTS;
    }
}
static void ohci_service(void){
    unsigned pending=__atomic_exchange_n(&ohci_pending,0,__ATOMIC_ACQUIRE);
    while(pending){
        OhHost *h=ohci+__builtin_ctz(pending);
        pending&=pending-1;
        if(!h->running)continue;
        unsigned flags=h->reg[3]&(OH_ROOT|OH_DONE|OH_ERROR);
        if(flags&OH_ROOT)oh_changes(h);
        if((flags&OH_ERROR)||((flags&OH_DONE)&&!oh_completed(h))){oh_halt(h);continue;}
        dma_publish32(h->reg+3,flags);
        h->reg[4]=OH_MASTER;
        if(h->status)io_again=1;
        if((h->changed||h->leds)&&!h->task.run&&!task_start(&h->task,h,oh_work))oh_halt(h);
    }
}
static void ohci_start(void){
    for(unsigned i=0;i<ohci_count;i++){
        OhciBus bus=ohci_bus[i];
        OhHost *h=ohci+i;
        if(h->dma)continue;
        h->reg=(volatile uint32_t *)bus.base;
        h->irq=bus.irq;h->slot=bus.slot;h->current=OH_PORTS;
        if((h->reg[0]&255)!=16||(h->reg[1]&256))continue;
        h->dma=dma_pages(bus.slot,2);
        if(!h->dma)continue;
        zero((void *)h->dma,8192);
        h->data=(uint8_t *)h->dma+4096;
        h->reg[5]=~0u;
        if(!ohci_route(h->irq,1)){pages_put((uintptr_t)h->dma);h->dma=NULL;continue;}
        h->running=1;
        if(!task_start(&h->task,h,oh_work))oh_halt(h);
    }
}
