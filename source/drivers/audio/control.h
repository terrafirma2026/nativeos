// Visible state. The desktop never touches MMIO or DMA memory.
#ifndef NATIVE_SOUND_CONTROL_H
#define NATIVE_SOUND_CONTROL_H
enum { SOUND_OUTPUT, SOUND_INPUT, HA_PORTS=6, SOUND_PORTS=32,
       OUTPUT_LEVEL=30, INPUT_LEVEL=50 };
typedef struct {
    const char *label;
    struct XSlot *usb;
    unsigned route;
} SoundPort;
typedef struct {
    SoundPort ports[SOUND_PORTS];
    unsigned count,selected,level,muted;
} SoundChannel;
typedef struct {
    SoundChannel channels[2];
    const char *status;
    unsigned peak,playing,listening;
} SoundControl;
static SoundControl sound={.channels={{.level=OUTPUT_LEVEL},{.level=INPUT_LEVEL,.muted=1}},
                           .status="No HD Audio controller"};
static unsigned sound_pending;
static int sound_active(unsigned in){return in?sound.listening:sound.playing;}
static struct XSlot *sound_usb(unsigned in){
    SoundChannel *ch=sound.channels+in;
    return ch->count?ch->ports[ch->selected].usb:NULL;
}
static int sound_add(unsigned in,const char *label,struct XSlot *usb,unsigned route){
    SoundChannel *ch=sound.channels+in;
    if(ch->count==SOUND_PORTS)return 0;
    ch->ports[ch->count++]=(SoundPort){label,usb,route};
    sound_pending|=1u<<in;
    return 1;
}
static void sound_remove(unsigned in,struct XSlot *usb){
    SoundChannel *ch=sound.channels+in;
    for(unsigned j=0;j<ch->count;j++)if(ch->ports[j].usb==usb){
        if(ch->selected==j){
            if(in){sound.listening=0;sound.peak=0;ch->muted=1;}
            else{sound.playing=0;ch->muted=0;}
            // The fallback endpoint must not inherit a headset's gain.
            ch->level=in?INPUT_LEVEL:OUTPUT_LEVEL;
            ch->selected=0;sound.status="USB audio disconnected";
        }else if(ch->selected>j)ch->selected--;
        ch->count--;
        for(unsigned k=j;k<ch->count;k++)ch->ports[k]=ch->ports[k+1];
        ch->ports[ch->count]=(SoundPort){0};return;
    }
}
enum { SOUND_OPEN,SOUND_PREVIEW,SOUND_VOLUME,SOUND_MUTE,SOUND_SELECT,SOUND_CLOSE };
static void sound_action(unsigned action,unsigned input,unsigned value);
#endif
