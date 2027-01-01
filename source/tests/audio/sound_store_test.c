// Exercise the real selection and persistence path with inert I/O. A restore
// must never start a stream, request a save or depend on enumeration order.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "drivers/audio/control.h"
#include "core/dma.h"
enum { HD_NODES=128, IO_STACK_PAGES=8 };
typedef uint64_t UINT64;
typedef struct {unsigned key,id;} Device;
typedef struct {unsigned count,node[8];} HDRoute;
typedef struct {unsigned id,address,ports[2];HDRoute routes[2][HA_PORTS];} HDCodec;
typedef struct {unsigned finished,error;EngineChannel channel;} UsbPcm;
static EngineChannel *ua_channel(UsbPcm *a){return &a->channel;}
typedef struct {UsbPcm stream[2];} UsbAudio;
typedef struct {Device *dev;} Host;
typedef struct XSlot {
    Host *host;UsbAudio *audio;
    unsigned vid,pid,port,route,slot,retiring,ready;
} XSlot;
static struct {
    Device *dev;HDCodec *codec;
    unsigned started,fault,stopping;
} hd;
static int audio_task,audio_control,audio_closing,failed,starts,saves;
static int eq(const uint8_t *a,const uint8_t *b,unsigned size){return !memcmp(a,b,size);}
static void io_lock(int *lock){assert(!*lock);*lock=1;}
static void io_unlock(int *lock){assert(*lock);*lock=0;}
static int audio_busy(void){return audio_control;}
static int ha_initialize(void){return 0;}
static int ha_stop(unsigned in){
    if(failed)return 0;
    if(in)sound.listening=0;else sound.playing=0;
    return 1;
}
static int ha_start(unsigned in){
    starts++;
    if(failed)return 0;
    if(in)sound.listening=1;else sound.playing=1;
    return 1;
}
static int ua_stream(XSlot *s,unsigned in,int start){return s->ready&&(start?ha_start(in):ha_stop(in));}
static int task_prepare(int *task,unsigned pages){return task&&pages;}
static void task_start(int *task,void *state,void (*fn)(void)){assert(task&&state);fn();}
static int ha_active(void){return sound.playing||sound.listening;}
static void ha_quiesce(void){}
static UINT64 ticks(void){return 1;}
static void ha_progress(UINT64 now){(void)now;}
static UINT64 ha_delay(UINT64 now,UINT64 delay){(void)now;return delay;}
static void save_sound(void){assert(!audio_control);saves++;}
#ifdef TEST_I2S
#define BOARD_I2S
#define AUDIO_NO_HDA
#define BOARD_AUDIO_NAME "Test codec"
#include "drivers/audio/pcm.h"
enum { BOARD_TX_I2S=46,BOARD_TX_CODEC=47,BOARD_HDMI_I2S=44,BOARD_HDMI_CODEC=45,BOARD_HDMI_ROUTE=2 };
enum { BOARD_AUDIO_FRAMES=PCM_FRAMES,BOARD_AUDIO_CONTROLLER=42,BOARD_AUDIO_CODEC=43 };
static int16_t pcm[2*PCM_FRAMES];
static void (*io_checkpoint)(void *);
static int done,ready;
static unsigned output;
static const char *board_headphones(void){return "Headphones";}
static int board_audio_ready(void){return ready==1;}
static unsigned board_audio_outputs(void){return ready==3?3:0;}
static unsigned board_audio_inputs(void){return ready==2?4:ready?3:0;}
static int16_t *board_audio_buffer(unsigned input,unsigned route){
    if((sound.playing&&!sound_usb(0))||(sound.listening&&!sound_usb(1)))return NULL;
    output=route+2*input;return pcm;
}
static unsigned board_audio_peak(void){done=0;return 80;}
static int board_audio_start(void){starts++;return 1;}
static void board_audio_stop(void){done=0;}
static int board_audio_result(void){return done;}
#endif
#include "drivers/audio/router.h"

static Device hda={0x8000fb00,0xa2f08086},xhci={0x8000a000,0xa2af8086};
static HDCodec codec={.id=0x10ec0255,.ports={2,1},
    .routes={{{2,{0x14,2}},{2,{0x21,3}}},{{3,{8,0x23,0x19}}}}};
static SoundChannel *out=sound.channels,*mic=sound.channels+1;
static void reset(void){
    sound=(SoundControl){.channels={{.level=OUTPUT_LEVEL},{.level=INPUT_LEVEL,.muted=1}}};
    sound_preferences=(SoundPreferences){0};
    hd.dev=&hda;hd.codec=&codec;hd.started=1;
    audio_closing=sound_pending=starts=saves=0;
}
#ifdef TEST_I2S
int main(void){
    reset();
    sound_arm_init();assert(!out->count);
    ready=1;sound_arm_init();assert(out->count==2&&mic->count==2&&mic->muted&&!sound.listening);
    Host host={&xhci};
    UsbAudio audio={0};
    XSlot headset={.host=&host,.audio=&audio,.vid=9,.pid=5,.port=2,.slot=1,.ready=1};
    assert(sound_add(0,"USB",&headset,0));
    for(unsigned i=0;i<2;i++)sound_action(SOUND_SELECT,0,0);
    assert(sound_usb(0)==&headset);
    sound_action(SOUND_SELECT,0,0);
    sound_action(SOUND_SELECT,0,0);
    assert(!sound_usb(0)&&sound_preferences.channels[0].kind==SOUND_I2S);
    sound_action(SOUND_PREVIEW,0,0);
    assert(output==1&&sound.playing&&starts==1&&pcm_peak(pcm,2*PCM_FRAMES));
    sound_remove(0,&headset);
    assert(sound_add(0,"USB",&headset,0));
    assert(audio_delay(0,10)==10);
    done=1;assert(audio_delay(0,10)==0);audio_service();
    assert(!sound.playing&&!done&&out->selected==1&&!sound_usb(0));
    sound_action(SOUND_PREVIEW,0,0);done=-1;audio_service();
    assert(!sound.playing&&strstr(sound.status,"failed"));
    sound_action(SOUND_MUTE,1,0);
    assert(sound.listening&&output==2&&!mic->muted);
    done=2;audio_service();
    assert(sound.listening&&sound.peak==40&&!done);
    unsigned before=starts;
    sound_action(SOUND_VOLUME,1,75);
    done=2;audio_service();
    assert(starts==before&&sound.peak==60&&sound_preferences.channels[1].muted);
    sound_action(SOUND_SELECT,1,0);
    assert(!sound.listening&&mic->muted&&!sound.peak&&mic->selected==1);
    sound_action(SOUND_MUTE,1,0);
    assert(sound.listening&&output==3);
    sound_action(SOUND_CLOSE,1,0);
    assert(!sound.listening&&mic->muted);
    sound_action(SOUND_MUTE,1,0);
    done=-1;audio_service();
    assert(!sound.listening&&mic->muted&&!done);
    sound_action(SOUND_SELECT,0,0);sound_action(SOUND_PREVIEW,0,0);
    assert(sound.playing&&sound_usb(0)==&headset);
    sound_action(SOUND_MUTE,1,0);
    assert(sound.playing&&sound.listening);
    sound_action(SOUND_CLOSE,1,0);
    assert(sound.playing&&!sound.listening);
    audio_quiesce();assert(!sound.playing);
    reset();ready=2;sound_arm_init();
    assert(!out->count&&mic->count==1&&mic->muted&&strstr(sound_label(1),"HDMI"));
    sound_action(SOUND_MUTE,1,0);
    assert(sound.listening&&output==4);
    sound_action(SOUND_VOLUME,1,75);
    SoundChoice c=sound_preferences.channels[1];
    assert(c.muted&&c.controller==44&&c.device==45&&sound_choice_valid(&c,1)&&!sound_choice_valid(&c,0));
    c.device=43;assert(!sound_choice_valid(&c,1));
    sound_action(SOUND_CLOSE,1,0);assert(!sound.listening&&mic->muted);
    SoundPreferences stored=sound_preferences;
    reset();assert(sound_add(1,"Other input",NULL,1));sound_arm_init();
    sound_preferences_load(&stored);
    assert(mic->selected==1&&mic->level==75&&mic->muted&&!sound.listening&&!starts);
    reset();ready=3;sound_arm_init();
    assert(out->count==2&&strstr(sound_label(0),"HDMI"));
    sound_action(SOUND_SELECT,0,0);sound_action(SOUND_PREVIEW,0,0);
    assert(output==3&&sound.playing);
    c=sound_preferences.channels[0];
    assert(c.controller==46+0x4000&&c.device==47+0x20000&&sound_choice_valid(&c,0));
    c.route=2;assert(!sound_choice_valid(&c,0));
    audio_quiesce();
    puts("PASS HDMI-only input, saved route, explicit unmute and close");
    puts("PASS shared I2S and USB routes, selection across replug, preview, fault and shutdown");
}
#else
static void analog(void){
    assert(sound_add(0,"Speakers",NULL,0));
    assert(sound_add(0,"Headphones",NULL,1));
    assert(sound_add(1,"Mic",NULL,0));
    sound_restore();
}
static void hda_test(void){
    reset();analog();
    assert(sound_preferences_valid(&sound_preferences));
    sound_action(SOUND_OPEN,0,0);
    sound_action(SOUND_PREVIEW,0,0);
    assert(!saves&&sound.playing);
    failed=1;sound_action(SOUND_VOLUME,0,93);failed=0;
    assert(!saves&&out->level==OUTPUT_LEVEL);
    sound_action(SOUND_SELECT,0,0);
    sound_action(SOUND_VOLUME,0,73);
    sound_action(SOUND_VOLUME,0,73);
    sound_action(SOUND_MUTE,0,0);
    assert(saves==3&&out->selected==1&&out->muted);
    sound_action(SOUND_MUTE,1,0);
    assert(sound.listening&&saves==3);
    sound_action(SOUND_VOLUME,1,44);
    sound_action(SOUND_CLOSE,1,0);
    assert(saves==4&&mic->muted&&!sound.listening);
    SoundPreferences p=sound_preferences;
    assert(p.channels[0].route==0x21&&p.channels[1].route==0x19&&p.channels[1].muted);
    reset();sound_preferences_load(&p);
    // The original headphones now occupy the first route.
    HDRoute tmp=codec.routes[0][0];
    codec.routes[0][0]=codec.routes[0][1];codec.routes[0][1]=tmp;
    analog();
    assert(!out->selected&&out->muted&&out->level==73);
    assert(mic->level==44&&mic->muted&&!starts&&!saves);
    reset();analog();codec.id++;
    sound_preferences_load(&p);codec.id--;
    assert(out->level==OUTPUT_LEVEL&&mic->level==INPUT_LEVEL);
    p.channels[1].muted=0;
    assert(!sound_preferences_valid(&p));sound_preferences_load(&p);
    assert(mic->muted&&!saves&&!starts);
    p.channels[1].muted=1;p.channels[0].level=101;
    assert(!sound_preferences_valid(&p));
}
static void usb_test(void){
    Host host={&xhci};
    UsbAudio audio={0};
    XSlot headset={.host=&host,.audio=&audio,.vid=0x1234,.pid=5,.port=2,.route=0x4321,
                   .slot=6,.ready=1};
    reset();analog();
    assert(sound_add(0,"Headset",&headset,0));
    sound_action(SOUND_SELECT,0,0);sound_action(SOUND_SELECT,0,0);
    sound_action(SOUND_VOLUME,0,81);
    assert(sound_usb(0)==&headset&&saves==3);
    SoundPreferences p=sound_preferences;
    assert(p.channels[0].kind==SOUND_USB);
    sound_remove(0,&headset);
    assert(!sound_usb(0)&&out->level==OUTPUT_LEVEL&&saves==3);
    reset();analog();
    assert(sound_add(0,"Headset",&headset,0));
    SoundPreferences other=p;
    other.channels[0].device^=1u<<16;
    sound_preferences_load(&other);
    assert(!sound_usb(0)&&out->level==OUTPUT_LEVEL);
    other=p;other.channels[0].bdf++;
    sound_preferences_load(&other);
    assert(!sound_usb(0)&&out->level==OUTPUT_LEVEL);
    sound_remove(0,&headset);sound_preferences_load(&p);
    XSlot wrong=headset;wrong.route=0x4322;
    assert(sound_add(0,"Headset",&wrong,0));sound_restore();
    assert(!sound_usb(0)&&out->level==OUTPUT_LEVEL);
    headset.slot=1;
    sound_action(SOUND_PREVIEW,0,0);
    assert(sound_add(0,"Headset",&headset,0));sound_restore();
    assert(!sound_usb(0)&&sound.playing);
    hd.stopping=1;audio_service();hd.stopping=0;
    assert(sound_usb(0)==&headset&&out->level==81&&!sound.playing&&!saves&&starts==1);
    headset.retiring=1;
    sound_action(SOUND_VOLUME,0,38);
    assert(!saves&&sound_preferences.channels[0].level==81);
    p.channels[0].route=0x4021;
    assert(!sound_preferences_valid(&p));
    audio_quiesce();sound_action(SOUND_MUTE,0,0);assert(!saves);
}
int main(void){
    hda_test();usb_test();
    puts("PASS sound preferences, physical route matching, hotplug, failed actions and mic safety");
}
#endif
