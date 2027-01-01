// One explicit choice per direction. Only bus/device/function, hardware
// IDs and physical ports survive re-enumeration. Never save a slot index,
// DMA address, stream state or permission to open a microphone.
enum { SOUND_HDA=1,SOUND_USB=2,SOUND_I2S=3 };
typedef struct {
    uint32_t bdf,controller,device,route;
    uint8_t port,kind,level,muted;
} SoundChoice;
typedef struct {SoundChoice channels[2];} SoundPreferences;
_Static_assert(sizeof(SoundPreferences)==40,"sound preferences layout");
static SoundPreferences sound_preferences;

#ifdef BOARD_I2S
static void sound_onboard(SoundChoice *p,unsigned in,unsigned route){
    p->kind=SOUND_I2S;p->route=route;
    if(route<BOARD_HDMI_ROUTE){
        p->controller=BOARD_AUDIO_CONTROLLER;p->device=BOARD_AUDIO_CODEC;
    }else if(in){
        p->controller=BOARD_HDMI_I2S;p->device=BOARD_HDMI_CODEC;
    }else{
        unsigned i=route-BOARD_HDMI_ROUTE;
        p->controller=BOARD_TX_I2S+0x4000*i;p->device=BOARD_TX_CODEC+0x20000*i;
    }
}
#endif
static int sound_choice_valid(const SoundChoice *p,unsigned in){
    if(!p->kind)return eq((const uint8_t *)p,(const uint8_t *)&(SoundChoice){0},sizeof *p);
    if(p->level>100||p->muted>1||(in&&!p->muted)||p->bdf>65535||
       !p->controller||p->controller==~0u||!p->device||p->device==~0u)return 0;
#ifdef BOARD_I2S
    if(p->kind==SOUND_I2S){
        if(p->bdf||p->port||p->route>BOARD_HDMI_ROUTE+!in)return 0;
        SoundChoice expected;
        sound_onboard(&expected,in,p->route);
        return p->controller==expected.controller&&p->device==expected.device;
    }
#endif
#ifndef AUDIO_NO_HDA
    if(p->kind==SOUND_HDA)return p->port<15&&p->route&&p->route<HD_NODES;
#endif
    if(p->kind!=SOUND_USB||!p->port||!(p->device&65535)||p->route>0xfffff)return 0;
    for(unsigned path=p->route;path;path>>=4)if(!(path&15))return 0;
    return 1;
}
static int sound_preferences_valid(const SoundPreferences *p){
    return sound_choice_valid(p->channels,0)&&sound_choice_valid(p->channels+1,1);
}
static int sound_identify(unsigned in,const SoundPort *port,SoundChoice *p){
    const XSlot *s=port->usb;
    const Device *dev;
    if(s){
        if(s->retiring||!s->host)return 0;
        dev=s->host->dev;
        p->kind=SOUND_USB;p->device=s->vid|(s->pid<<16);
        p->port=s->port;p->route=s->route;
    }else{
#ifdef BOARD_I2S
        sound_onboard(p,in,port->route);
        return 1;
#elif defined(AUDIO_NO_HDA)
        return 0;
#else
        if(!hd.started||hd.fault||!hd.codec||port->route>=hd.codec->ports[in])return 0;
        const HDRoute *r=&hd.codec->routes[in][port->route];
        if(!r->count)return 0;
        dev=hd.dev;
        p->kind=SOUND_HDA;p->device=hd.codec->id;
        p->port=hd.codec->address;p->route=r->node[in?r->count-1:0];
#endif
    }
    if(!dev)return 0;
    p->bdf=(dev->key>>8)&65535;p->controller=dev->id;
    return 1;
}
// USB can enumerate while onboard audio is active. Defer selection until the
// transaction has returned and any active stream has retired.
static void sound_restore(void){
    for(unsigned in=0;in<2;in++){
        if(!(sound_pending&(1u<<in))||sound_active(in))continue;
        sound_pending&=~(1u<<in);
        const SoundChoice *p=sound_preferences.channels+in;
        if(!p->kind)continue;
        SoundChannel *c=sound.channels+in;
        for(unsigned j=0;j<c->count;j++){
            SoundChoice live={.level=p->level,.muted=p->muted};
            if(!sound_identify(in,c->ports+j,&live)||
               !eq((const uint8_t *)&live,(const uint8_t *)p,sizeof live))continue;
            c->selected=j;c->level=p->level;c->muted=in||p->muted;
            break;
        }
    }
}
static void sound_preferences_load(const SoundPreferences *p){
    if(!sound_preferences_valid(p))return;
    sound_preferences=*p;sound_pending=3;sound_restore();
}
static int sound_remember(unsigned in){
    const SoundChannel *c=sound.channels+in;
    if(c->selected>=c->count)return 0;
    const SoundPort *port=c->ports+c->selected;
    if(port->usb&&!port->usb->ready)return 0;
    SoundChoice choice={.level=c->level,.muted=in||c->muted};
    SoundChoice *p=sound_preferences.channels+in;
    if(!sound_identify(in,port,&choice)||!sound_choice_valid(&choice,in)||
       eq((const uint8_t *)&choice,(const uint8_t *)p,sizeof choice))return 0;
    *p=choice;
    return 1;
}
