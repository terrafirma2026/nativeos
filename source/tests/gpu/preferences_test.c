// Exercise the real settings records, layout validator and restore path.
// Simulate workspace, GPU inventory and platform services on the host.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "filesystem/volume.h"
#include "platform/profile.h"
#include "drivers/gpu/output.h"
#include "../../display/canvas.h"
#include "ui/adapters/displays.h"
static struct {Display mode;} gpu_fb[DISPLAY_MAX];
static unsigned gpu_count;
static uint64_t gpu_sink_id[DISPLAY_MAX];
#include "drivers/gpu/layout.h"

enum {GPU_INTEL,GPU_BOCHS};
typedef struct {unsigned id;} Adapter;
static Adapter adapter;
static struct {Adapter *device;unsigned generation,kind,restore;} gpu;
static struct {unsigned phase;} trial;
static struct {unsigned scale;const char *message;} displays;
static unsigned changed,requests,choice;
static UiMode offered[4];
static unsigned available;
static void output_changed(void){changed++;}
static unsigned ui_modes(unsigned id,UiMode *out,unsigned *current){
    assert(connected.count==1&&id==connected.monitors[0].id);
    memcpy(out,offered,available*sizeof *out);
    *current=0;
    return available;
}
static int mode_request(unsigned id,unsigned index,unsigned revision,int restoring){
    assert(restoring&&!gpu.restore&&revision==monitor_revision&&id==connected.monitors[0].id);
    assert(index&&index<available);
    requests++;choice=index;
    return 1;
}

typedef struct {uint8_t data[2048];unsigned size;} File;
static File files[2];
static unsigned locked,opened,writable,writes,short_write;
static void (*on_write)(void);
static unsigned slot(const char *path){
    if(!strcmp(path,"/workspace/.native-settings.0"))return 0;
    assert(!strcmp(path,"/workspace/.native-settings.1"));
    return 1;
}
static int ws_stat(const char *path,unsigned h,unsigned *a){
    assert(!h);
    a[0]=files[slot(path)].size;a[1]=0100644;a[2]=0;
    return a[0]?0:2;
}
static int ws_open(const char *path,unsigned flags,unsigned *h){
    unsigned i=slot(path);
    assert(locked&&!opened);
    if(flags==1)assert(files[i].size);
    else assert(flags==(files[i].size?2u:42u));
    writable=flags!=1;
    *h=opened=i+1;
    return 0;
}
static int ws_close(unsigned h){
    assert(h&&h==opened);
    opened=writable=0;
    return 0;
}
static int ws_io(unsigned h,int writing,uint64_t pos,uint8_t *b,unsigned n,unsigned *done){
    assert(h&&h==opened&&!pos&&!!writing==writable);
    File *f=files+h-1;
    assert(n<=sizeof f->data);
    if(writing){
        writes++;
        if(on_write)on_write();
        if(short_write)n=short_write;
        memcpy(f->data,b,n);
        if(f->size<n)f->size=n;
    }else{
        assert(n==f->size);
        memcpy(b,f->data,n);
    }
    *done=n;
    return 0;
}

#define eq same_bytes
typedef struct {uint32_t data[10];} SoundPreferences;
static int sound_preferences_valid(const SoundPreferences *s){return !s->data[0];}
// Run the real load, debounce, pending snapshot and flush code without
// actual wall time or a disk task. The timer only makes the job runnable.
static unsigned power_pending,speed_sequence,confirmed,refuse_task;
static uint64_t now;
static const char *settings_warning;
static SoundPreferences sound_preferences;
static struct {int pointer_step;} panel;
static struct {unsigned solid,clock_off,blank_minutes,wall,last_target,dirty,borrowed;} desk;
typedef struct NativeTimer {void (*fire)(struct NativeTimer *,uint64_t);uint64_t at;} NativeTimer;
typedef struct {int run;} Task;
static Task desktop_job;
static uint64_t ticks(void){return now;}
static uint64_t ticks_ms(unsigned ms){return ms;}
static int tick_before(uint64_t a,uint64_t b){return a<b;}
static void timer_cancel(NativeTimer *t){t->at=0;}
static void timer_at_ticks(uint64_t at,NativeTimer *t){t->at=at;}
static void timer_after_ms(unsigned ms,NativeTimer *t){t->at=now+ms;}
static int task_start_pages(Task *job,Task *owner,void (*run)(void),unsigned pages){
    assert(job==owner&&owner==&desktop_job&&!job->run&&pages);
    if(refuse_task)return 0;
    job->run=1;run();job->run=0;return 1;
}
static void change_wall(unsigned solid){desk.solid=solid;}
static void sound_preferences_load(const SoundPreferences *p){sound_preferences=*p;}
typedef struct {uint32_t a;} Cpu;
static Cpu cpu_leaf(unsigned leaf,unsigned sub){assert(leaf==1&&!sub);return (Cpu){0x506e3};}
static const struct {unsigned count;} cpu_topology={4};
static unsigned speed_confirmed(unsigned ratio){assert(ratio);return confirmed;}
static int apply_frequency(unsigned mhz,uint32_t *state){state[0]=mhz;return 1;}
int ws_ready(void){return 1;}
static int ws_idle(void){return !opened&&!locked;}
void ws_save_begin(void){assert(ws_idle());locked=1;}
void ws_save_end(void){assert(locked&&!opened);locked=0;}
static int ws_change(unsigned op,const char *path,const char *to){
    unsigned i=slot(path);
    assert(op==13&&!to&&i<2&&locked&&!opened&&short_write);
    files[i]=(File){0};
    return 0;
}
#include "ui/adapters/settings.h"

static int flush(void){
    assert(pending_settings.dirty);
    settings_flush();
    assert(!opened&&!locked);
    return !pending_settings.dirty&&!settings_warning;
}
static void reload(void){
    gpu.restore=0;
    settings_load();
    assert(!opened&&!locked&&!pending_settings.dirty);
}
static void reset(void){
    assert(!opened);
    memset(files,0,sizeof files);
    writes=short_write=changed=requests=choice=0;
    panel.pointer_step=0;
    now=0;confirmed=4;desk.wall=1;desk.solid=desk.clock_off=desk.last_target=desk.blank_minutes=0;
    sound_preferences=(SoundPreferences){0};reload();
    displays.scale=100;displays.message=NULL;
    gpu.device=&adapter;adapter.id=0x19128086;
    gpu.kind=GPU_INTEL;gpu.generation=trial.phase=0;
    gpu_sink_id[0]=0x123456789abcdef0ULL;gpu_sink_id[1]=0x9876543210abcdefULL;
    available=3;
    offered[0]=(UiMode){1920,1080,60000};
    offered[1]=(UiMode){1280,720,60000};
    offered[2]=(UiMode){1280,720,59940};
}
static void single(unsigned w,unsigned h){
    gpu_count=1;
    gpu_fb[0].mode=(Display){NULL,w,h,w,0};
    connected=(MonitorList){.count=1,.monitors={
        {.id=17,.width=w,.height=h,.selectable=1,.active=1,.primary=1}}};
}
static void pair(void){
    single(1920,1080);
    gpu_count=connected.count=2;
    gpu_fb[1].mode=(Display){NULL,1280,720,1280,0};
    connected.index[1]=1;
    connected.monitors[0].primary=0;
    connected.monitors[0].x=-1920;connected.monitors[0].y=-120;
    connected.monitors[1]=(UiMonitor){.id=18,.width=1280,.height=720,
                                      .selectable=1,.active=1,.primary=1};
}
static void layout_test(void){
    reset();pair();displays.scale=125;
    reload();
    assert(!gpu.restore&&!settings_sequence&&!settings_warning&&!writes&&!requests);
    save_display();
    assert(flush()&&writes==1&&settings_sequence==1);
    save_display();
    assert(flush()&&writes==1);
    reload();assert(settings_sequence==1&&gpu.restore);
    displays.scale=100;
    UiMonitor *m=connected.monitors;
    UiMonitor first=m[0];m[0]=m[1];m[1]=first;
    connected.index[0]=1;connected.index[1]=0;
    m[0].x=1920;m[0].primary=0;
    m[1].x=m[1].y=0;m[1].primary=1;
    restore_display();
    assert(changed==1&&!requests&&outputs.primary==0&&displays.scale==125);
    assert(m[0].id==18&&m[0].primary&&!m[0].x&&!m[0].y);
    assert(m[1].id==17&&!m[1].primary&&m[1].x==-1920&&m[1].y==-120);
    assert(outputs.heads[0].x==1920&&outputs.heads[0].y==120);
    unsigned rev=ui_display_revision();
    gpu_sink_id[0]^=1ULL<<48; // identical dimensions, different display
    assert(find_display(&connected)<0&&!recall_display(&connected));
    displays.scale=150;save_display();
    assert(flush());reload();assert(settings_sequence==2);
    assert(recall_display(&connected)&&displays.scale==150);
    gpu_sink_id[0]^=1ULL<<48;
    assert(recall_display(&connected)&&displays.scale==125);
    assert(ui_display_revision()==rev+2);
    m[0].id++;assert(!recall_display(&connected));m[0].id--;
    adapter.id++;assert(!recall_display(&connected));adapter.id--;
    preferences.profile[find_display(&connected)].entry[0].x=-1900;
    assert(!recall_display(&connected)&&ui_display_revision()==rev+2);
    puts("PASS reordered monitor layout, primary, scale, separate sink profiles and overlap rejection");
    reset();pair();gpu.generation=1;displays.scale=175;save_display();
    assert(flush());gpu.generation=0;reload();
    displays.scale=100;connected.monitors[0].y=0;
    restore_display();
    assert(!requests&&displays.scale==175&&connected.monitors[0].y==-120);
    connected.monitors[0].width--;
    assert(!recall_display(&connected));
    puts("PASS post-hotplug settings restore matching geometry without replaying hardware modes");
}

static void modes_test(void){
    reset();single(1280,720);
    trial.phase=1;save_mode(17,59940);save_display();
    assert(!pending_settings.dirty&&!preferences.profile[0].count);
    trial.phase=0;save_display();
    assert(flush());reload();assert(settings_sequence==1);
    single(1920,1080);gpu.restore=0;restore_display();
    assert(!requests&&!changed); // geometry alone never authorizes a mode
    single(1280,720);save_mode(17,59940);
    displays.scale=150;save_display();
    assert(flush());reload();assert(settings_sequence==2);
    single(1920,1080);gpu.restore=0;
    gpu_sink_id[0]++;restore_display();gpu_sink_id[0]--;
    gpu.generation=1;restore_display();gpu.generation=0;
    available=2;restore_display(); // 60 Hz is not 59.94 Hz
    available=3;offered[2].width++;restore_display();offered[2].width--;
    assert(!requests&&!changed);
    restore_display();
    assert(requests==1&&choice==2&&!changed);
    offered[0]=offered[2];single(1280,720);displays.scale=100;
    restore_display();
    assert(requests==1&&changed==1&&displays.scale==150);
    reset();single(1280,720);gpu_sink_id[0]=0;
    save_mode(17,60000);
    assert(!preferences.profile[0].entry[0].rate&&displays.message);
    single(1920,1080);restore_display();assert(!requests);
    gpu.kind=GPU_BOCHS;single(1280,720);save_mode(17,0);
    offered[0].millihz=offered[1].millihz=0;
    assert(flush());reload();assert(settings_sequence==1);
    single(1920,1080);gpu.restore=0;restore_display();
    assert(requests==1&&choice==1);
    puts("PASS confirmed exact modes only, rate and sink changes, replug, current mode and DISPI");
}

static SettingsRecord record(unsigned i){
    SettingsRecord r;
    assert(files[i].size==sizeof r);
    memcpy(&r,files[i].data,sizeof r);
    return r;
}
static void replace(unsigned i,SettingsRecord r){
    r.crc=settings_crc(&r,offsetof(SettingsRecord,crc));
    memcpy(files[i].data,&r,sizeof r);files[i].size=sizeof r;
}
static void recovery_test(void){
    reset();pair();save_display();assert(flush());
    File good=files[0];
    displays.scale=150;save_display();
    short_write=32;
    assert(!flush()&&pending_settings.dirty&&!files[1].size);
    assert(settings_sequence==1&&!memcmp(&good,files,sizeof good));
    short_write=0;
    assert(flush()&&settings_sequence==2);
    SettingsRecord latest=record(1);
    assert(latest.sequence==2&&latest.value.profile[0].scale==150);
    files[1].data[offsetof(SettingsRecord,crc)]^=1;
    reload();
    assert(settings_sequence==1&&preferences.profile[0].scale==100);
    // Even a record with a recomputed checksum must pass field validation.
    SettingsRecord bad=latest;
    bad.value.profile[0].scale=123;replace(1,bad);
    reload();assert(settings_sequence==1);
    bad=latest;bad.value.profile[0].entry[1].id=17;replace(1,bad);
    reload();assert(settings_sequence==1);
    replace(1,latest);reload();
    assert(settings_sequence==2&&preferences.profile[0].scale==150);
    desk.clock_off=1;save_desktop();short_write=32;
    assert(!flush()&&settings_sequence==2);
    short_write=0;reload();
    assert(settings_sequence==2&&!desk.clock_off);
    desk.solid=1;save_desktop();
    assert(flush()&&record(0).sequence==3);
    puts("PASS short writes on new and existing slots, corrupt newest record and validated fallback");
}
static void protection_test(void){
    reset();single(1920,1080);
    files[0].size=sizeof(SettingsRecord);memset(files[0].data,7,files[0].size);
    files[1].size=12;memcpy(files[1].data,"unrelated!!!",12);
    File before[2];memcpy(before,files,sizeof before);
    reload();save_display();
    assert(!flush()&&!writes&&!memcmp(before,files,sizeof before));
    files[1]=(File){0};reload();save_display();
    assert(flush()&&writes==1&&record(1).sequence==1);
    assert(!memcmp(files,before,sizeof *before));
    desk.clock_off=1;save_desktop();
    assert(!flush()&&writes==1&&!memcmp(files,before,sizeof *before));
    reset();single(1920,1080);save_display();assert(flush());
    // An external editor can update either the sequence or just a field
    // in the selected record after load but before our delayed flush.
    for(unsigned i=0;i<2;i++){
        reload();desk.solid=1;save_desktop();
        SettingsRecord other=record(0);other.sequence+=i;
        other.value.clock_off^=1;replace(i,other);
        memcpy(before,files,sizeof before);
        assert(!flush()&&writes==1&&!memcmp(before,files,sizeof before));
    }
    puts("PASS unrelated files protected and concurrent external edits refused");
    reset();single(1920,1080);save_display();assert(flush());
    SettingsRecord conflict=record(0);
    conflict.value.clock_off=1;
    replace(1,conflict);
    memcpy(before,files,sizeof before);
    save_desktop();
    assert(!flush()&&!memcmp(before,files,sizeof before));
    reload();assert(settings_warning&&!settings_sequence);
    puts("PASS conflicting copies of the same generation never overwrite each other");
}
static void edit_clock(void){
    on_write=NULL;
    desk.clock_off=1;
    save_desktop();
}
static void global_test(void){
    reset();single(1280,720);
    save_mode(17,59940);
    single(1920,1080);trial.phase=1;
    panel.pointer_step=3;
    desk.blank_minutes=15;desk.solid=desk.clock_off=1;save_desktop();
    sound_preferences.data[1]=42;save_sound();
    save_frequency(2100);
    NativeTimer *timer=&pending_settings.timer;
    assert(!settings_dispatch()&&timer->at&&!writes);
    now=timer->at;timer->fire(timer,0);
    assert(!writes&&pending_settings.due);
    assert(settings_dispatch()&&writes==1&&!pending_settings.dirty);
    desk.clock_off=desk.solid=desk.blank_minutes=0;sound_preferences=(SoundPreferences){0};
    panel.pointer_step=0;
    trial.phase=0;reload();
    assert(panel.pointer_step==3);
    assert(desk.blank_minutes==15&&desk.clock_off&&desk.solid&&desk.last_target==2100&&sound_preferences.data[1]==42);
    assert(preferences.profile[0].entry[0].w==1280&&preferences.profile[0].entry[0].rate==59941);
    confirmed=3;save_frequency(2600);
    assert(!flush()&&pending_settings.dirty&&writes==1);
    now=pending_settings.confirm_until;
    assert(!flush()&&settings_warning&&writes==1);
    assert(record(0).value.mhz==2100);
    puts("PASS deferred global save, sound and desktop round trip, confirmed CPU and display only");

    reset();desk.solid=1;save_desktop();
    on_write=edit_clock;
    assert(!flush()&&pending_settings.dirty&&writes==1);
    assert(record(0).value.solid&&!record(0).value.clock_off);
    assert(flush()&&writes==2&&record(1).value.clock_off);
    puts("PASS a local edit during a suspended write stays pending for the next record");

    reset();power_pending=1;desk.blank_minutes=5;save_desktop();
    short_write=16;
    assert(settings_dispatch()&&pending_settings.power_error&&!settings_sequence);
    short_write=0;save_desktop();
    assert(settings_dispatch()&&!pending_settings.power_error&&settings_sequence==1);
    power_pending=0;
    SettingsRecord bad=record(0);
    assert(!bad.value.pointer_step);
    bad.value.pointer_step=4;replace(0,bad);reload();
    assert(settings_warning&&!settings_sequence&&!panel.pointer_step);
    bad.value.pointer_step=0;bad.value.blank_minutes=600;
    replace(0,bad);reload();
    assert(settings_warning&&!settings_sequence);
    puts("PASS shutdown drain, failed write warning and unsupported blanking interval rejected");

    // Unrelated device wakes can re-enter the power path before a retry fires.
    reset();power_pending=refuse_task=1;save_desktop();
    assert(settings_dispatch()&&timer->at);
    assert(settings_dispatch()&&timer->at);
    assert(!settings_dispatch()&&pending_settings.power_error);
    assert(!timer->at&&!pending_settings.due&&!pending_settings.dirty&&!writes);
    power_pending=refuse_task=0;
    save_desktop();now=timer->at;timer->fire(timer,0);
    assert(settings_dispatch()&&writes==1&&!pending_settings.power_error);
    puts("PASS exhausted power-save retries cancel the timer and permit the next save");
}
int main(void){
    layout_test();modes_test();recovery_test();protection_test();global_test();
    assert(!locked&&!opened);
    return 0;
}
