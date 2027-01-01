// A fixed-capacity foreground host for ABI 1.0. Each bit in ready names
// one instance. The only asynchronous producer is its one-shot timer.
#ifndef NATIVE_ELAPSED_HOST_H
#define NATIVE_ELAPSED_HOST_H
#include "elf.h"
#include "../sdk/elapsed.c"
enum { ELAPSED_SLOTS=2 };
#ifndef PANEL_TEST
#include "core/memory/identity.h"
#include "core/memory/pages.h"
static uint8_t *elapsed_page(void){
    uint64_t page=pages_get(1,0);
    if(page&&!identity_code(identity_root,page,APP_PAGE)){pages_put(page);return NULL;}
    return (uint8_t *)(uintptr_t)page;
}
#endif
typedef struct {
    NativeTimer alarm;
    NativeInstance id;
    uint64_t grants;
    unsigned event,opened,version,armed;
    NativeAppStep *step;
    _Alignas(16) unsigned char state[APP_STATE];
} ElapsedSlot;
typedef struct {
    char text[N_TEXT_MAX+1];
    unsigned version;
} ElapsedLabel;
static struct {
    ElapsedSlot slot[ELAPSED_SLOTS],*caller;
    ElapsedLabel label[ELAPSED_SLOTS],frame[ELAPSED_SLOTS];
    uint64_t generation[ELAPSED_SLOTS],worst_late,worst_step,skipped;
    unsigned next,ready,live,alarms;
} elapsed;
static unsigned elapsed_memory(void){
    unsigned bytes=0;
    for(unsigned i=0;i<ELAPSED_SLOTS;i++)if(elapsed.slot[i].version)bytes+=APP_PAGE;
    return bytes;
}
static void elapsed_post(ElapsedSlot *s,unsigned event){
    s->event=event;
    elapsed.ready|=1u<<(s-elapsed.slot);
}
static void elapsed_fire(NativeTimer *t,uint64_t late){
    (void)late;
    ElapsedSlot *s=(ElapsedSlot *)t; // NativeTimer is the first member.
    s->armed=0;
    elapsed.alarms--;
    elapsed_post(s,N_TIMER);
}
static int elapsed_permit(NativeInstance self,unsigned grant){
    ElapsedSlot *s=elapsed.caller;
    return s&&self&&s->id==self&&(s->grants&grant);
}
static int32_t elapsed_text(NativeInstance self,const char *text,uint32_t length){
    if(!elapsed_permit(self,N_TEXT))return N_STALE;
    if(!text||length>N_TEXT_MAX)return N_INVALID;
    for(unsigned i=0;i<length;i++)if(text[i]<32||text[i]>126)return N_INVALID;
    unsigned i=(unsigned)(elapsed.caller-elapsed.slot);
    char *dst=elapsed.label[i].text;
    for(unsigned j=0;j<length;j++)dst[j]=text[j];
    dst[length]=0;
    if(shown(APP_ELAPSED+i))desk.dirty=1;
    return N_OK;
}
static int32_t elapsed_wake(NativeInstance self,uint64_t due){
    if(!elapsed_permit(self,N_ALARM))return N_STALE;
    ElapsedSlot *s=elapsed.caller;
    if(!timer_at_ticks(due,&s->alarm))return N_INVALID;
    if(!s->armed){s->armed=1;elapsed.alarms++;}
    if(s->event==N_TIMER){
        s->event=0;elapsed.ready&=~(1u<<(s-elapsed.slot));
    }
    return N_OK;
}
static void elapsed_open(unsigned i){
    ElapsedSlot *s=elapsed.slot+i;
    if(s->id)return; // A close still in the queue owns this slot until delivery.
    ElapsedLabel *label=elapsed.label+i;
    *label=(ElapsedLabel){0};
    if(!hz||elapsed.generation[i]==UINT64_MAX>>8){
        copy_text(label->text,sizeof label->text,"Timer unavailable");
        return;
    }
    unsigned version=store_installed(0);
    const NativeAppInfo *metadata=&native_app_info;
    NativeAppStep *step=native_app_step;
    AppImage image;
    if(version){
        unsigned n=0;
        const uint8_t *bytes=store_payload(0,&n);
        uint8_t *page=elapsed_page();
        if(!page||!app_load(bytes,n,version,page,&image)){
            if(page)pages_put((uintptr_t)page);
            copy_text(label->text,sizeof label->text,page?"Package rejected":"Code page unavailable");
            return;
        }
        // Only the exact pinned, relocation-free callback can reach this slot.
        step=(NativeAppStep *)(uintptr_t)page;
        metadata=&image.info;
    }else if(!app_compatible(metadata)){
        copy_text(label->text,sizeof label->text,"Unsupported ABI");
        return;
    }
    *s=(ElapsedSlot){.alarm={.fire=elapsed_fire},.id=(++elapsed.generation[i]<<8)|(i+1),
                     .grants=metadata->required,.version=version,.step=step};
    label->version=version;
    elapsed.live++;
    elapsed_post(s,N_OPEN);
}
static void elapsed_disarm(ElapsedSlot *s){
    if(s->armed&&timer_cancel(&s->alarm)){s->armed=0;elapsed.alarms--;}
}
static void elapsed_close(unsigned i){
    ElapsedSlot *s=elapsed.slot+i;
    if(!s->id)return;
    elapsed_disarm(s);
    s->grants=0;
    elapsed_post(s,N_CLOSE);
}
static void elapsed_release(unsigned i){
    ElapsedSlot *s=elapsed.slot+i;
    elapsed_disarm(s);
    elapsed.ready&=~(1u<<i);
    if(s->version)pages_put((uintptr_t)s->step);
    *s=(ElapsedSlot){0};
    elapsed.live--;
}
// One application call per turn. No references into the instance
// reach the drawing commands. A close can therefore retire even mid-frame.
static void elapsed_dispatch(void){
    unsigned i=elapsed.next;
    if(!(elapsed.ready&(1u<<i)))i^=1;
    ElapsedSlot *s=elapsed.slot+i;
    unsigned event=s->event;
    if(!event)return;
    elapsed.next=i^1;
    elapsed.ready&=~(1u<<i);
    s->event=0;
    uint64_t start=ordered_time(),due=0;
    if(event==N_TIMER){
        due=s->alarm.due;
        uint64_t late=start-due;
        if(late>elapsed.worst_late)elapsed.worst_late=late;
        elapsed.skipped+=late/hz;
    }
    const NativeServices api={sizeof api,N_APP_MAJOR,N_APP_MINOR,s->grants,hz,elapsed_text,elapsed_wake};
    const NativeEvent e={sizeof e,event,start,due};
    int rc=N_OK;
    if(event!=N_CLOSE||s->opened){
        elapsed.caller=s;
        rc=s->step(&api,s->id,s->state,&e);
        elapsed.caller=NULL;
        s->opened=1;
    }
    uint64_t duration=ordered_time()-start;
    if(event!=N_CLOSE){
        tasks[APP_ELAPSED+i].ticks+=duration;
        tasks[APP_ELAPSED+i].calls++;
    }
    if(duration>elapsed.worst_step)elapsed.worst_step=duration;
    if(event==N_CLOSE||rc!=N_OK){
        elapsed_release(i);
        if(event==N_CLOSE){
            // Close and reopen may have arrived in one input batch.
            if(desk.windows[APP_ELAPSED+i].visible)elapsed_open(i);
        }else{
            app_closed(APP_ELAPSED+i);
            desk.dirty=1;
        }
    }
}
static void elapsed_quiesce(void){
    for(unsigned i=0;i<ELAPSED_SLOTS;i++){
        app_closed(APP_ELAPSED+i);
        elapsed_close(i);
    }
    while(elapsed.ready)elapsed_dispatch();
}
static void elapsed_snapshot(void){
    for(unsigned i=0;i<ELAPSED_SLOTS;i++)elapsed.frame[i]=elapsed.label[i];
}
#endif
