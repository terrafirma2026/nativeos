// xHCI root ports and bounded hub trees. IRQs wake core 0, which drains the event ring,
// debounces connections and frees device DMA only after Disable Slot.
static void desktop_key(unsigned,unsigned);
#include "../transfer.h"
#include "../classes/hid/keyboard.h"
#include "../host/config.h"
#include "../classes/hid/hid.h"
#include "../../../core/dma.h"
typedef struct MouseInput MouseInput;
typedef struct XCompletion XCompletion;
typedef volatile UINT32 XTrb[4];
// One link record closes each page. Keep one other position free.
enum { X_EVENTS=4096/sizeof(XTrb), X_BATCH=32, X_RING_DATA=X_EVENTS-1, X_RING_CAPACITY=X_RING_DATA-1 };
typedef struct {
    XTrb *p;
    UINT16 tail;
    UINT8 cycle,ep,stages,kind,fault,managed;
    UINT16 payload,packet;
    UINT8 burst,superspeed;
    EngineChannel channel;
    UINT64 active;
    UsbQueue queue;
    XCompletion *wait;
} XRing;
enum {
    X_STOPPED,X_DISCOVERED,X_HANDOFF,X_RESET,X_CONFIGURE,X_PROBING,X_NO_IRQ,
    X_RUNNING=10,X_HALTING,X_HALT_FAILED
};
static inline const char *xirq_error(unsigned state){
    if(state==X_NO_IRQ)return "No interrupt route";
    if(state==X_PROBING)return "Interrupt startup incomplete";
    return NULL;
}
enum { X_MOUNTS=8 }; // Filesystem volume names are independent of controller slots.
typedef struct XHost XHost;
typedef struct XSlot {
    XHost *host;
    struct UsbAudio *audio;
    struct UsbBinding *external;
    unsigned diag,slot,port,speed,vid,pid,cls,protocol,in,ready,keys;
    UINT64 capacity;
    UINT32 sector_size,tag;
    unsigned phase,sense,stalls,writable,ejected,protection,cache,mode;
    unsigned failed_io,failed_phase,failed_lba,failed_result,writes,slowest;
    UINT8 *input,*output,*data,*tree,*bot;
    UsbInterfaces available;
    unsigned class_due,bulk_in,bulk_out;
    XRing ep0,rx,tx;
    XRing *extra; // lazy DCI table for class drivers with additional endpoints
    unsigned extra_mask;
    UINT64 key_pending,probe_due;
    unsigned probe_tries,storage_probe;
    unsigned retiring,packet,route,tt,ports,changes,waiting;
    BootKeyboard keyboard;
    HidKeys key_plan;
    unsigned iface,led_sent;
    MouseInput *mouse;
    UINT64 led_pending;
    IoMutex serial;
    unsigned users,ejecting,stopped;
} XSlot;
// The xHC can address at most 32 contexts of 64 bytes. Store the CPU-only
// record after that range and release the page last on successful removal.
enum { SLOT_RECORD=32*64 };
_Static_assert(32*sizeof(XRing)<=4096,"endpoint table exceeds page");
_Static_assert(SLOT_RECORD+sizeof(XSlot)<=4096,"slot page overflow");
enum { ROOT_IDLE,ROOT_RESET,ROOT_RECOVER };
typedef struct {UINT64 due;unsigned waiting,phase;} RootPort;
struct XHost {
    Device *dev;
    IntxSource pin;
    volatile UINT8 *cap,*op,*db,*intr;
    unsigned controller,ports,slots,stride,head,cycle,state,used,code;
    unsigned mode,changes,attached,removed,quarantined,last_port,last_connected,backlog;
    UINT64 due;
    RootPort *root;
    XRing command;
    XTrb *events;
    UINT64 *dcbaa;
    XSlot **slots_used,*address_hub;
    unsigned address_port,cursor;
    unsigned waits;
    IoMutex command_lock;
    unsigned command_fault;
    IoTask task;
};
static UsbDispatch host_returns;
static XHost *xhosts;
static unsigned xhost_count;
static XHost *xhost_for(const Device *d){
    if(!d||d->class_rev>>8!=0x0c0330)return NULL;
    for(unsigned i=0;i<xhost_count;i++)if(xhosts[i].dev==d)return xhosts+i;
    return NULL;
}
static void retire_branch(XHost *,unsigned,unsigned);
static unsigned usb_more,usb_closing,usb_pins,usb_starting;
// Core 0 owns all deadline changes. An ISR only advances usb_irqs.
// Rebuild once after a deadline or task transition, never on an idle turn.
static UINT64 usb_seen,usb_next;
static unsigned usb_dirty,usb_deferred;
static inline void xdeadline(XHost *hc,UINT64 due){
    hc->due=due;
    usb_dirty=1;
}
static __attribute__((noinline)) UINT64 usb_retime(void){
    UINT64 next=0;
    for(unsigned i=0;i<xhost_count;i++){
        XHost *hc=xhosts+i;
        if(hc->state==X_RUNNING&&!hc->task.run&&hc->due&&(!next||tick_before(hc->due,next)))
            next=hc->due;
    }
    usb_dirty=0;
    return usb_next=next;
}
static inline UINT64 usb_deadline(void){
    return usb_dirty?usb_retime():usb_next;
}
// A sleeping caller or lock waiter still has a live reference. Retirement
// blocks new users immediately. The last release wakes the topology task.
static int xpin(XSlot *s){
    if(!s||s->retiring)return 0;
    s->users++;usb_pins++;
    return 1;
}
static void xunpin(XSlot *s){
    usb_pins--;
    if(!--s->users&&s->retiring)xdeadline(s->host,1);
}
static void xled(XSlot *s);
static void xunlock(XSlot *s){
    io_unlock(&s->serial);
    if(s->protocol&HID_KEYS)xled(s);
    if(s->class_due)xdeadline(s->host,1);
    xunpin(s);
}
static int xlock(XSlot *s){
    if(!xpin(s))return 0;
    io_lock(&s->serial);
    if(!s->retiring)return 1;
    xunlock(s);
    return 0;
}
static inline int usb_idle(void){
    if(usb_starting||usb_pins||host_returns.first)return 0;
    for(unsigned i=0;i<xhost_count;i++)if(xhosts[i].task.run||xhosts[i].waits)return 0;
    return 1;
}
// Only foreground code changes topology. Maintain one invalidation counter
// instead of summing per-host diagnostics on every network packet.
static unsigned usb_revision;
static inline void desktop_media(void);
static inline void desktop_keys_changed(void);
static void usb_changed(void){usb_revision++;desktop_media();}
static void xport_change(XHost *hc,unsigned port,UINT32 st){
    hc->changes++;hc->last_port=port;hc->last_connected=st&1;
    usb_changed();
}
// No live slot pointer crosses removal. A released key can leave one
// harmless early alarm, but never a repeated key from a retired device.
static UINT64 repeat_due;
static inline void repeat_hint(UINT64 due){
    if(due&&(!repeat_due||tick_before(due,repeat_due)))repeat_due=due;
}
static void usb_repeats(UINT64 now){
    if(!repeat_due||tick_before(now,repeat_due))return;
    repeat_due=0;
    for(unsigned i=0;i<xhost_count;i++){
        XHost *hc=xhosts+i;
        if(hc->state!=X_RUNNING)continue;
        for(unsigned j=0;j<hc->used;j++){
            XSlot *s=hc->slots_used[j];
            if(!s||s->retiring||!s->keyboard.due)continue;
            keyboard_tick(&s->keyboard,now,hz);
            repeat_hint(s->keyboard.due);
        }
    }
}
#include "controller.h"
#include "endpoints.h"
#include "../host/host.h"
static unsigned xfree_index(XHost *hc){
    unsigned i=0;
    while(i<hc->used&&hc->slots_used[i])i++;
    return i;
}
static XSlot *xfind(XHost *hc,unsigned port,unsigned route){
    for(unsigned i=0;i<hc->used;i++){
        XSlot *s=hc->slots_used[i];
        if(s&&s->port==port&&s->route==route)return s;
    }
    return NULL;
}
// A nonzero address_port reserves address zero until Address Device.
// A NULL hub with a reservation means the owner is a root port.
static void xrelease_address(XHost *hc){
    hc->address_hub=NULL;hc->address_port=0;
}
static void retire_branch(XHost *hc,unsigned root,unsigned route){
    for(unsigned i=0;i<hc->used;i++){
        XSlot *s=hc->slots_used[i];
        if(!s)continue;
        if(s->port==root&&!s->retiring&&usb_branch(route,s->route)){
            if(hc->address_hub==s)xrelease_address(hc);
            xslot_stop(s,0);
            s->probe_due=0;
            s->retiring=1;s->key_pending=0;s->ready=0;
            if(hc->waits)io_again=1;
        }
    }
    xdeadline(hc,1);
}
// PORTSC has mixed access types. Preserve power, indicators and wake enables,
// never echo PED (write one to disable) or strobe a link change.
static void xclear(volatile UINT8 *reg,UINT32 st){
    if(st&0xfe0000){
        xwr(reg,0,st&(0xe000e00u|0xfe0000u));
        (void)mm32(reg,0);
    }
}
static void xchange(XHost *hc,unsigned port){
    if(!port||port>hc->ports)return;
    volatile UINT8 *reg=xport(hc,port);
    UINT32 st=mm32(reg,0);
    if(st==0xffffffff)return;
    xclear(reg,st);
    if(hc->state!=X_RUNNING)return;
    RootPort *p=hc->root+port;
    if(!(st&(1u<<17))){
        // A Port Reset Change normally arrives well before the watchdog.
        if(p->phase==ROOT_RESET&&(st&(1u<<21))&&!(st&16)){
            p->phase=ROOT_RECOVER;p->due=ticks()+ticks_ms(20);xdeadline(hc,1);
        }
        return;
    }
    if(p->phase!=ROOT_IDLE)xrelease_address(hc);
    xport_change(hc,port,st);
    // A quick replug can produce just one latched change with CCS already set.
    retire_branch(hc,port,0);
    *p=(RootPort){.due=(st&1)?ticks()+ticks_ms(100):0};
}
#include "../host/class_host.h"
#include "../classes/hid/host_input.h"
#include "../classes/audio/audio.h"
// A parked transfer is indexed by the same ring as streaming traffic.
// Match its TRB even during retirement so cancellation can drain safely.
static XCompletion *xtransfer_event(XHost *hc,UINT64 ptr,unsigned slot,unsigned ep,unsigned result,unsigned left){
    if(!slot||slot>hc->used||(!ptr&&result!=14&&result!=15))return NULL;
    XSlot *s=hc->slots_used[slot-1];
    if(!s||s->slot!=slot)return NULL;
    XRing *r=ep==1?&s->ep0:usb_host_dci(s,ep);
    if(!r)return NULL;
    XCompletion *c=r->wait;
    if(c){
        // A short control read reports its residue before the status stage.
        if(ep==1&&result==13){
            unsigned data=r->tail<2?r->tail+X_RING_DATA-2:r->tail-2;
            if(!c->result&&c->residual&&r->stages==3&&ptr==(UINTN)r->p[data])*c->residual=left;
            return NULL;
        }
        return ptr==c->target||(ep==1&&xcontrol_fault(r,ptr,result))?c:NULL;
    }
    if(s->retiring)return NULL;
    if(r->active)usb_host_event(s,r,ptr,result,left);
    else if(s->audio&&ep>1&&ep==s->audio->stream[ep&1].pipe.ep)ua_event(s,ptr,ep,result,left);
    else if(ptr)hid_event(s,ptr,ep,result,left);
    return NULL;
}
#include "../classes/hid/bind_hid.h"
#include "../classes/storage/mass_storage.h"
static int driver_bind_usb(XSlot *,const UsbConfig *,unsigned);
// Enumeration runs only on attachment. Keep it out of the hot event path.
static __attribute__((cold)) void xbind(XHost *,unsigned,unsigned,unsigned,unsigned,unsigned);
#include "hub.h"
static __attribute__((cold)) int xconfigure(XSlot *s){
    UINT8 *a=s->data;
    if(!xctrl(s,0x680,0x200,0,9)||a[0]!=9||a[1]!=2)return 0;
    unsigned n=u16le(a+2),cfg=a[5];
    if(n<18||n>4096||!cfg||!xctrl(s,0x680,0x200,0,n))return 0;
    UsbConfig config;
    if(!usb_parse_config(&config,a,n,s->speed,s->route)||a[5]!=cfg)return 0;
    return config.function.cls?driver_bind_usb(s,&config,cfg):usb_class_discover(s,&config);
}
// Use hardware slot IDs as the event index. Enable Slot may choose any
// free ID, so move a failed probe with no ID back to our provisional cell.
static int xassign(XHost *hc,unsigned index,unsigned id){
    if(!id||id>hc->slots)return 0;
    XSlot *s=hc->slots_used[index],*prior=hc->slots_used[id-1];
    if(prior&&prior->slot)return 0;
    hc->slots_used[index]=prior;
    hc->slots_used[id-1]=s;
    if(id>hc->used)hc->used=id;
    s->slot=id;
    return 1;
}
static void xbind(XHost *hc,unsigned index,unsigned port,unsigned route,unsigned speed,unsigned tt){
    if(index>=hc->slots||hc->slots_used[index])return;
    UINT8 *page=xpage(hc,1);
    if(!page)return;
    XSlot *s=(void *)(page+SLOT_RECORD);
    s->host=hc;s->output=page;
    hc->slots_used[index]=s;
    if(index==hc->used)hc->used++;
    hc->attached++;usb_changed();
    s->port=port;s->speed=speed;s->route=route;s->tt=tt;
    if(!s->speed||s->speed>5)return;
    s->input=xpage(hc,1);s->data=xpage(hc,1);
    if(!s->input||!s->data||!xring(hc,&s->ep0))return;
    unsigned id=0;
    if(!xcommand(hc,s,9<<10,0,&id)||!xassign(hc,index,id))return;
    if(s->retiring)return;
    hc->dcbaa[s->slot]=(UINTN)s->output;
    UINT32 *ctl=(void *)s->input;
    xcontext(s,0);
    unsigned packet=s->speed>=4?512:s->speed==3?64:8;
    xendpoint(s,&s->ep0,1,X_CONTROL,packet,0);
    if(!xep_command(s,11,0,(UINTN)ctl))return;
    if(!s->retiring)s->probe_due=ticks()+ticks_ms(5);
}
static __attribute__((cold)) int xdescribe(XSlot *s){
    XHost *hc=s->host;
    UINT32 *ctl=(void *)s->input;
    if(s->retiring||!xctrl(s,0x680,0x100,0,8))return 0;
    if(s->speed==1&&s->data[7]!=8){
        unsigned m=s->data[7];if(m!=16&&m!=32&&m!=64)return 0;
        ctl[1]=2;
        cp(s->input+2*hc->stride,s->output+hc->stride,hc->stride);
        UINT32 *ep=(void *)(s->input+2*hc->stride);
        ep[1]=(ep[1]&65535)|(m<<16);
        if(!xep_command(s,13,0,(UINTN)ctl))return 0;
    }
    if(!xctrl(s,0x680,0x100,0,18)||s->data[0]!=18||s->data[1]!=1)return 0;
    s->vid=u16le(s->data+8);s->pid=u16le(s->data+10);
    return !s->retiring&&xconfigure(s);
}
// Resume only an addressed slot. A storage device may schedule another
// readiness check. Never expose a half-configured or disconnected disk.
static __attribute__((cold)) void xprobe(XSlot *s){
    s->probe_due=0;
    int ok=s->cls==USB_STORAGE?xcapacity(s):xdescribe(s);
    if(s->retiring||s->probe_due)return;
    s->storage_probe=0;
    s->ready=ok;
    usb_changed();
#ifdef usb_log
    if(ok&&s->cls==USB_AUDIO)usb_log("USB audio ready\n");
    if(ok&&s->cls==USB_HID){
        if(s->protocol&HID_KEYS)usb_log("USB keyboard ready\n");
        if(s->protocol&HID_POINTER)usb_log("USB mouse ready\n");
    }
#endif
    if(ok)xmount(s);
    if(!ok&&!s->diag&&s->host->code!=1)s->diag=s->host->code;
}
static int root_allowed(const XHost *hc,unsigned port){
    return !hc->address_port||(!hc->address_hub&&hc->address_port==port);
}
static void xattach(XHost *hc,unsigned port){
    RootPort *p=hc->root+port;
    volatile UINT8 *reg=xport(hc,port);
    UINT32 st=mm32(reg,0);
    if(st!=0xffffffff&&(st&(1u<<17))){xchange(hc,port);return;}
    unsigned phase=p->phase;
    *p=(RootPort){0};
    if(phase!=ROOT_IDLE)xrelease_address(hc);
    if(!(st&1)||st==0xffffffff||xfind(hc,port,0))return;
    unsigned index=xfree_index(hc);
    if(index>=hc->slots){p->waiting=1;return;}
    if(phase==ROOT_RESET){
        // Lost interrupt: check once on timeout, with the same recovery
        // interval as the interrupt path. Do not restart a stuck reset.
        if((st&18)!=2)return;
        xclear(reg,st);
        hc->address_port=port;
        p->phase=ROOT_RECOVER;p->due=ticks()+ticks_ms(20);
        return;
    }
    if(!(st&2)){
        if(phase!=ROOT_IDLE)return;
        hc->address_port=port;
        p->phase=ROOT_RESET;p->due=ticks()+hz;
        xwr(reg,0,(st&0xe000e00)|16);
        return;
    }
    xbind(hc,index,port,0,(st>>10)&15,0);
}
static void xdetach(XHost *hc,unsigned index){
    XSlot *s=hc->slots_used[index];
    unsigned id=s->slot;
    // xHCI 4.6.4: consume outstanding transfer events before Disable Slot.
    if(!s->stopped&&(!id||usb_host_stop_slot(s))){
        xslot_stop(s,1);
        s->stopped=1;
    }
    // Queue nodes can live inside the slot page. Finish their callbacks before
    // allowing the controller to recycle this slot ID or freeing its pages.
    if(s->stopped&&usb_host_callbacks(s))return;
    int disabled=s->stopped&&(!id||xcmd(hc,10,id,0,NULL));
    usb_changed();
    if(s->external){
        usb_class_detach(s->external);
        usb_class_scan(usb_class_id(s));
    }
    if(s->audio)ua_disconnect(s);
    if(s->mouse){panel.pointer=panel.buttons=0;desktop_mouse(panel.mx,panel.my,0,0);}
    for(unsigned i=0;i<X_MOUNTS;i++)if(s==usb_disk[i]){
#ifdef USB_WORKSPACE
        lost_workspace(i);
#endif
        ws_usb_remove(i);usb_disk[i]=NULL;
    }
    s->key_pending=0;
    if(!disabled){
        // A timeout does not prove that the controller stopped bus mastering.
        // Never release those pages or reuse this entry until a controller reset.
        s->retiring=2; s->port=256;hc->quarantined++;return;
    }
    if(id){hc->dcbaa[id]=0;fence();}
    usb_class_release(s);
    if(s->audio)for(unsigned in=0;in<2;in++)pages_put((UINTN)s->audio->stream[in].pipe.dma);
    pages_put((UINTN)s->input);
    if(s->audio&&(void *)s->audio!=s->data+1024)pages_put((UINTN)s->audio);
    pages_put((UINTN)s->tree);pages_put((UINTN)s->bot);
    pages_put((UINTN)s->data);pages_put((UINTN)s->ep0.p);
    pages_put((UINTN)s->rx.p);pages_put((UINTN)s->tx.p);
    for(unsigned m=s->extra_mask;m;m&=m-1)pages_put((UINTN)s->extra[__builtin_ctz(m)].p);
    if(s->extra)pages_put((UINTN)s->extra);
    hc->slots_used[index]=NULL;
    pages_put((UINTN)s->output);
    while(hc->used&&!hc->slots_used[hc->used-1])hc->used--;
    hc->removed++;
    for(unsigned j=0;j<hc->used;j++){
        XSlot *u=hc->slots_used[j];
        if(!u)continue;
        if(!u->retiring&&u->waiting){u->changes|=u->waiting;u->waiting=0;}
    }
    for(unsigned i=1;i<=hc->ports;i++)if(hc->root[i].waiting){
        hc->root[i].waiting=0;hc->root[i].due=ticks()+ticks_ms(100);
    }
}
static int xheld(const UINT64 *held,unsigned port){
    return (held[port>>6]>>(port&63))&1;
}
// Keep a held branch intact until the last user leaves. Other root ports
// can still advance. Retire children before parents.
// Rebuild the deadline after each action because a command can drain port
// changes, retire other slots or release address zero. Never cache a pointer.
static unsigned xpick(XHost *hc,UINT64 now){
    unsigned item=0,depth=0;
    // xHCI root port IDs are eight bits. Mark pinned branches once.
    UINT64 held[4]={0};
    if(usb_pins)for(unsigned i=0;i<hc->used;i++){
        XSlot *s=hc->slots_used[i];
        if(s&&s->users&&s->retiring==1)held[s->port>>6]|=1ULL<<(s->port&63);
    }
    xdeadline(hc,1);
    for(unsigned i=0;i<hc->used;i++){
        XSlot *s=hc->slots_used[i];
        if(!s||s->retiring!=1||xheld(held,s->port))continue;
        unsigned d=usb_depth(s->route);
        if(!item||d>depth){item=hc->ports+1+i;depth=d;}
    }
    if(item)return item;
    unsigned span=hc->ports+hc->used;
    item=hc->cursor;
    UINT64 next=0;
    for(unsigned n=0;n<span;n++){
        item=item<span?item+1:1;
        UINT64 due;
        if(item<=hc->ports){
            if(!root_allowed(hc,item)||xheld(held,item))continue;
            due=hc->root[item].due;
        }else{
            XSlot *s=hc->slots_used[item-hc->ports-1];
            if(!s||s->retiring||xheld(held,s->port))continue;
            due=s->led_pending?s->ep0.channel.end:
                s->class_due&&!io_locked(&s->serial)?1:
                s->ready&&s->cls==USB_HUB?hub_due(s):s->probe_due;
        }
        if(!due)continue;
        if(!tick_before(now,due))return item;
        if(!next||tick_before(due,next))next=due;
    }
    xdeadline(hc,next);
    return 0;
}
static __attribute__((cold)) void xtopology(XHost *hc){
    unsigned item=xpick(hc,ticks());
    if(item){
        hc->cursor=item;
        if(item<=hc->ports)xattach(hc,item);
        else{
            unsigned i=item-hc->ports-1;
            XSlot *s=hc->slots_used[i];
            if(s->retiring)xdetach(hc,i);
            else if(s->led_pending){
                // A wedged SET_REPORT must not hold up keyboard input.
                // Leave EP0 fenced until slot release.
                xcancel(&s->ep0);
                s->led_pending=0;
                if(!xstop_endpoint(s,&s->ep0))retire_branch(hc,s->port,s->route);
            }
            else if(s->class_due&&!io_locked(&s->serial)&&xlock(s)){
                s->class_due=0;
                int ok=usb_class_probe(s);
                if(s->cls==USB_EXTERNAL&&s->ready!=(unsigned)ok){s->ready=ok;usb_changed();}
                xunlock(s);
            }
            else if(s->probe_due)xprobe(s);
            else xhub_service(s);
        }
        xpick(hc,ticks());
    }
}
static void xtopology_run(void){
    xtopology(executing->work.owner);
    usb_dirty=1; // Its next deadline is eligible again when the task returns.
}
// A checkpoint may borrow every ring except its caller's. Remember the
// skipped ring for the foreground without making the parked caller spin.
static inline UINT64 usb_window(UINT64 now,UINT64 delay,int reserve){
    if(usb_more||host_returns.first||(!reserve&&(usb_deferred||usb_seen!=usb_irqs)))return 0;
    delay=remaining(now,delay,repeat_due);
    return usb_closing?delay:remaining(now,delay,usb_deadline());
}
static void usb_drain(void *owner,UINT64 irq){
    int notified=usb_seen!=irq;
    usb_seen=irq;
    for(unsigned i=0;i<xhost_count;i++){
        XHost *hc=xhosts+i;
        if(hc->state!=X_RUNNING||(!notified&&!hc->backlog))continue;
        if(hc==owner)hc->backlog=usb_deferred=1;
        else xdrain(hc,NULL,X_BATCH);
    }
}
static inline void usb_progress(void *owner,unsigned backlog){
    UINT64 irq=usb_irqs;
    if(backlog||usb_seen!=irq)usb_drain(owner,irq);
}
// Only a due topology task needs a scheduling pass. Rotate the first
// eligible controller, and use one timestamp for all of its peers.
static XHost *usb_ready_host(UINT64 now){
    static unsigned next;
    for(unsigned n=0;n<xhost_count;n++){
        if(next>=xhost_count)next=0;
        XHost *hc=xhosts+next++;
        if(hc->state==X_RUNNING&&!hc->task.run&&hc->due&&!tick_before(now,hc->due))return hc;
    }
    return NULL;
}
static void usb_service(void){
    unsigned backlog=usb_more|usb_deferred;
    if(backlog)usb_more=usb_deferred=0;
    usb_progress(NULL,backlog);
    if(host_returns.first)usb_dispatch(&host_returns);
    UINT64 due=usb_closing?0:usb_deadline();
    if(due){
        UINT64 now=ticks();
        XHost *hc=tick_before(now,due)?NULL:usb_ready_host(now);
        if(hc){
            if(!io_park)xtopology(hc);
            else if(task_start(&hc->task,hc,xtopology_run))usb_dirty=1;
            else xdeadline(hc,now+ticks_ms(50));
        }
    }
    if(repeat_due)usb_repeats(ticks());
}
static void xhalt(XHost *hc){
    xwr(hc->op,0,0);
    if(!usb_irq_stop(hc->dev,&hc->mode,&hc->pin))hc->state=X_HALT_FAILED;
}
// The startup task alone touches a controller until its DMA rings and
// vector are live and the first command completes. Other hosts can run
// during ownership handoff, reset and the command wait.
static __attribute__((cold)) void xonline(XHost *hc){
    if(xstart(hc)){
        xdrain(hc,NULL,X_BATCH);
        UINT64 settled=ticks()+ticks_ms(100);
        for(unsigned i=1;i<=hc->ports;i++){
            volatile UINT8 *reg=xport(hc,i);
            UINT32 st=mm32(reg,0);
            if(st==0xffffffff)continue;
            xclear(reg,st);
            if(st&1)hc->due=hc->root[i].due=settled;
        }
        hc->state=X_RUNNING;
#ifdef usb_log
        usb_log("xHCI online\n");
#endif
        usb_dirty=1;
        usb_changed();
    }else{
        // Failed setup releases the route. Never recycle DMA while a
        // controller might still own it.
        if(hc->mode){
            xhalt(hc);
            if(!xwait(hc->op,4,1,1))hc->state=X_HALT_FAILED;
            else channel_quiesce(&hc->command.channel);
        }
#ifdef usb_log
        if(xirq_error(hc->state))usb_log("xHCI interrupt unavailable\n");
#endif
    }
    usb_starting--;
}
static void xonline_run(void){
    xonline(executing->work.owner);
}
// Flush while the controller can still complete transfers. A failed eject
// must reach the power caller before it tears down the desktop or drivers.
static int usb_flush_all(void){
    extern void ws_end(void);
    ws_end();
    for(unsigned i=0;i<X_MOUNTS;i++)if(usb_disk[i]){
#ifdef USB_WORKSPACE
        if(is_workspace(i)){
            if(!usb_flush(i))return 0;
            continue;
        }
#endif
        if(!usb_eject(i))return 0;
    }
    return 1;
}
static int usb_halt_probe(void *ctx){
    (void)ctx;
    int result=IO_DONE;
    for(unsigned i=0;i<xhost_count;i++){
        XHost *hc=xhosts+i;
        if(hc->state!=X_HALTING)continue;
        UINT32 status=mm32(hc->op,4);
        if(status==~0u)hc->state=X_HALT_FAILED;
        else if(status&1){
            channel_quiesce(&hc->command.channel);
            for(unsigned j=0;j<hc->used;j++)if(hc->slots_used[j])xslot_stop(hc->slots_used[j],1);
            hc->state=X_STOPPED;
        }
        else result=IO_PENDING;
    }
    if(usb_dispatch(&host_returns))result=IO_PENDING;
    return result;
}
static void usb_quiesce(void){
    usb_closing=1;
    usb_more=usb_deferred=usb_dirty=0;
    usb_next=0;
    repeat_due=0;
    // Failed starts already requested a halt in xonline. Stop every live
    // host before parking, so even several hung controllers cost one timeout.
    unsigned started=0;
    for(unsigned i=0;i<xhost_count;i++){
        XHost *hc=xhosts+i;
        if(hc->state!=X_RUNNING)continue;
        hc->state=X_HALTING;
        xcancel(&hc->command);
        // The earlier usb_closing fence still permits flush and audio
        // teardown. Revoke device access only when RUN will be cleared.
        for(unsigned j=0;j<hc->used;j++){
            XSlot *s=hc->slots_used[j];
            if(!s)continue;
            if(!s->retiring)s->retiring=1;
            xslot_stop(s,0);
        }
        xhalt(hc);
        started++;
    }
    if(!started||io_probe(usb_halt_probe,NULL,NULL,ticks()+hz,ticks_ms(1))==IO_DONE)return;
    // A timeout or missing MMIO never proves that DMA has stopped. Keep
    // all rings, slot contexts and transfer pages reserved through reset.
    for(unsigned i=0;i<xhost_count;i++)
        if(xhosts[i].state==X_HALTING)xhosts[i].state=X_HALT_FAILED;
}
