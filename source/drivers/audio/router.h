// One selection per direction. The old owner stops before a selection
// changes. An input is never left open when the Sound page closes.
#include "ui/adapters/sound_store.h"
static int sound_stream(unsigned in,int start){
    XSlot *usb=sound_usb(in);
    if(usb)return ua_stream(usb,in,start);
#ifdef BOARD_I2S
    _Static_assert((unsigned)PCM_FRAMES==BOARD_AUDIO_FRAMES,"I2S preview length");
    if(!start){
        board_audio_stop();
        if(in)sound.listening=sound.peak=0;
        else sound.playing=0;
        return 1;
    }
    SoundChannel *ch=sound.channels+in;
    int16_t *pcm=board_audio_buffer(in,ch->ports[ch->selected].route);
    if(!pcm)return 0;
    if(!in)for(unsigned i=0;i<PCM_FRAMES;i+=256){
        pcm_ping(pcm+2*i,i,256,2,ch->level);
        if(io_checkpoint&&i+256<PCM_FRAMES)io_checkpoint(&audio_control);
    }
    if(audio_closing||!board_audio_start()){board_audio_stop();return 0;}
    sound.status="I2S   /   48 kHz   /   PL330 DMA";
    if(in)sound.listening=1;else sound.playing=1;
    return 1;
#elif defined(AUDIO_NO_HDA)
    return 0;
#else
    return start?ha_start(in):ha_stop(in);
#endif
}
static const char *sound_label(unsigned in){
    if(sound_usb(in))return "USB audio   /   48 kHz PCM";
#ifdef BOARD_I2S
    SoundChannel *ch=sound.channels+in;
    if(in&&ch->count&&ch->ports[ch->selected].route==BOARD_HDMI_ROUTE)
        return "HDMI input   /   48 kHz stereo";
    if(!in&&ch->count&&ch->ports[ch->selected].route>=BOARD_HDMI_ROUTE)
        return "HDMI output   /   48 kHz stereo";
    return BOARD_AUDIO_NAME "   /   48 kHz stereo";
#else
    return "HD Audio   /   48 kHz stereo";
#endif
}
#ifdef AUDIO_NO_HDA
static void sound_arm_init(void){
    sound.status="No audio device";
#ifdef BOARD_I2S
    if(board_audio_ready()){
        sound_add(0,board_headphones(),NULL,0);
        sound_add(0,"Speaker",NULL,1);
    }
    unsigned outputs=board_audio_outputs();
    if(outputs&1)sound_add(0,"HDMI OUT 0",NULL,BOARD_HDMI_ROUTE);
    if(outputs&2)sound_add(0,"HDMI OUT 1",NULL,BOARD_HDMI_ROUTE+1);
    unsigned inputs=board_audio_inputs();
    if(inputs&1)sound_add(1,"Onboard mic",NULL,0);
    if(inputs&2)sound_add(1,"Mic jack",NULL,1);
    if(inputs&(1u<<BOARD_HDMI_ROUTE))sound_add(1,"HDMI input",NULL,BOARD_HDMI_ROUTE);
    if(sound.channels[0].count||sound.channels[1].count)sound.status=sound_label(!sound.channels[0].count);
#endif
}
#endif
static int sound_stop(unsigned in){
    return !sound_active(in)||sound_stream(in,0);
}
// Return true only for a successful change that should be persisted.
static int sound_change(unsigned action,unsigned in,unsigned value){
    if(action==SOUND_CLOSE){
        sound_stop(1);sound.channels[1].muted=1;return 0;
    }
    if(in>1)return 0;
#ifndef AUDIO_NO_HDA
    if(!hd.started&&hd.dev&&!hd.fault)ha_initialize();
#endif
    if(sound_pending)sound_restore();
    SoundChannel *c=&sound.channels[in];
    if(!c->count)return 0;
    if(action==SOUND_OPEN){
#ifndef BOARD_I2S
        if(!sound_usb(in))return 0;
#endif
        if(!sound_active(in))sound.status=sound_label(in);
        return 0;
    }
#ifdef BOARD_I2S
    // A level change only scales the meter. Never restart the codec
    // while dragging the slider or unmute a newly selected microphone.
    if(in&&sound.listening&&!sound_usb(1)&&action==SOUND_VOLUME&&value){
        c->level=value>100?100:value;
        return 1;
    }
#endif
    if(!sound_stop(in)||!c->count)goto failed;
    if(action==SOUND_VOLUME)c->level=value>100?100:value;
    if(action==SOUND_MUTE)c->muted=!c->muted;
    if(action==SOUND_SELECT){
        c->selected=(c->selected+1)%c->count;
#ifdef BOARD_I2S
        if(in)c->muted=1;
#endif
        sound.status=sound_label(in);
    }
    if(!c->muted&&c->level&&(in||action==SOUND_PREVIEW)){
        // Do not start DMA unless its completion can retire asynchronously.
        if(!task_prepare(&audio_task,IO_STACK_PAGES))goto failed;
        if(!sound_stream(in,1))goto failed;
    }
    return action==SOUND_SELECT||action==SOUND_VOLUME||(!in&&action==SOUND_MUTE);
failed:
    if(in)c->muted=1;
#ifdef BOARD_I2S
    if(in&&c->count&&!sound_usb(1)&&c->ports[c->selected].route==BOARD_HDMI_ROUTE)
        sound.status="Start hdmi stream with 48 kHz stereo PCM";
    else if(!in&&c->count&&!sound_usb(0)&&c->ports[c->selected].route>=BOARD_HDMI_ROUTE)
        sound.status="Check the HDMI display and 48 kHz stereo support";
    else
#endif
        sound.status="Audio stream unavailable";
    return 0;
}
static void sound_action(unsigned action,unsigned in,unsigned value){
    io_lock(&audio_control);
    int changed=!audio_closing&&sound_change(action,in,value)&&sound_remember(in);
    if(sound_pending)sound_restore();
    io_unlock(&audio_control);
    if(changed)save_sound();
}
static inline UsbPcm *active_usb(unsigned in){
    if(!sound_active(in))return NULL;
    XSlot *s=sound_usb(in);
    return s&&!s->retiring?s->audio->stream+in:NULL;
}
// Completion drops RUN immediately. The route and endpoint teardown can
// then park without delaying the dispatcher or a different controller.
static void audio_retire(void){
    io_lock(&audio_control);
    if(audio_closing)goto done;
#ifdef BOARD_I2S
    for(unsigned in=0;in<2;in++){
        if(!sound_active(in)||sound_usb(in))continue;
        int result=board_audio_result();
        if(!result)continue;
        if(in&&result==2){
            sound.peak=board_audio_peak()*sound.channels[1].level/100;
            continue;
        }
        sound_stop(in);
        if(in)sound.channels[1].muted=1;
        sound.status=result<0?"Onboard audio transfer failed":sound_label(in);
    }
#endif
#ifndef AUDIO_NO_HDA
    if(hd.stopping&1)ha_stop(0);
    if(hd.stopping&2)ha_stop(1);
#endif
    for(unsigned in=0;in<2;in++){
        UsbPcm *a=active_usb(in);
        if(!a)continue;
        if(!a->finished&&!channel_expired(ua_channel(a),ticks()))continue;
        int failed=a->error||!a->finished;
        if(!sound_stop(in)||failed){
            sound.status="USB audio transfer failed";
            if(in)sound.channels[1].muted=1;
        }
    }
done:
    if(sound_pending)sound_restore();
    io_unlock(&audio_control);
}
static UINT64 stream_delay(UINT64 now,UINT64 delay){
#ifndef AUDIO_NO_HDA
    if(hd.stopping)return 0;
    if(ha_active())delay=ha_delay(now,delay);
#endif
#ifdef BOARD_I2S
    if(((sound.playing&&!sound_usb(0))||(sound.listening&&!sound_usb(1)))&&board_audio_result())return 0;
#endif
    Engine turn={now,delay};
    for(unsigned in=0;in<2;in++){
        UsbPcm *a=active_usb(in);
        if(!a)continue;
        if(a->finished)return 0;
        channel_due(ua_channel(a),&turn);
    }
    return turn.delay;
}
// A completed HDA stream can still need teardown after RUN is cleared.
static inline unsigned audio_work(void){
    unsigned work=sound.playing|sound.listening;
#ifndef AUDIO_NO_HDA
    work|=hd.stopping;
#endif
    return work;
}
static inline int audio_ready(void){
    return audio_work()&&!audio_busy();
}
static inline UINT64 audio_delay(UINT64 now,UINT64 delay){
    return delay&&audio_ready()?stream_delay(now,delay):delay;
}
static void audio_service(void){
    if(!audio_ready())return;
    UINT64 now=ticks();
#ifndef AUDIO_NO_HDA
    if(ha_active())ha_progress(now);
    void *owner=&hd;
#else
    void *owner=&audio_control;
#endif
    if(!stream_delay(now,1))task_start(&audio_task,owner,audio_retire);
}
static void audio_quiesce(void){
    audio_closing=1;
    io_lock(&audio_control);
    for(unsigned in=0;in<2;in++)if(sound_usb(in))sound_stop(in);
#ifdef BOARD_I2S
    board_audio_stop();
#endif
#ifndef AUDIO_NO_HDA
    ha_quiesce();
#endif
    io_unlock(&audio_control);
}
