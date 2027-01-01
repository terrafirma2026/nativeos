// One short playback session. All codec transfers advance on STOP, and
// DMA event 0 hands the final FIFO drain back to the one-shot clock.
#include "drivers/dma/pl330.h"
#include "es8388.h"
enum { I2S_BASE=BOARD_AUDIO_CONTROLLER, DMA_BASE=0xfea10000u, AUDIO_BYTES=4*BOARD_AUDIO_FRAMES,
       AUDIO_PAGES=(AUDIO_BYTES+PL330_PROGRAM+4095)/4096 };
enum { AU_IDLE,AU_SETUP,AU_SETTLE,AU_UNMUTE,AU_RUN,AU_DRAIN,AU_CANCEL };
static struct {
    RkI2c bus;
    Pl330 dma;
    uint64_t due;
    uint8_t *area;
    unsigned slot,phase,step,pins,speaker;
    int done;
    volatile unsigned underrun;
} au;
#include "rk3588_wiring.h"
int board_audio_ready(void){return au.bus.mhz&&!channel_draining(&au.dma.channel);}
int board_audio_result(void){return au.done;}
static void audio_amp_enable(int on){
    uintptr_t port=rk_gpio(3)+(au.speaker?4:0);
    unsigned bit=au.speaker?1:128;
    rk_bits(port,bit,on?bit:0);
}
static void audio_end(int status){
    if(au.pins)audio_amp_enable(0);
    if(au.phase==AU_RUN||au.phase==AU_DRAIN){
        write32(I2S_BASE+0x14,4);
        write32(I2S_BASE+0x10,0);
        write32(I2S_BASE+0x1c,0);
        if(!pl330_end(&au.dma,status<=0))status=-1;
        write32(I2S_BASE+0x20,1);
    }
    if(au.area&&!channel_busy(&au.dma.channel)){
        arm_dma_free(au.area);
        au.area=NULL;
    }
    au.underrun=0;
    au.done=status;
    au.phase=au.bus.phase||au.bus.result?AU_CANCEL:AU_IDLE;
    if(au.phase==AU_IDLE)au.due=0;
}
void board_audio_stop(void){
    if(au.phase!=AU_IDLE||au.area)audio_end(0);
    au.done=0;
}
int16_t *board_audio_buffer(unsigned route){
    if(!board_audio_ready()||route>1||au.phase!=AU_IDLE||au.area||!rk_powered(RK_AUDIO)||
       !rk_clocks(7,17)||!audio_idle()||!audio_pins()||!rk_clocks(7,0xf1))return NULL;
    au.speaker=route;
    au.area=arm_dma_pages(au.slot,AUDIO_PAGES);
    if(!au.area)return NULL;
    if(!dma_span32(au.area,AUDIO_PAGES*4096)){audio_end(0);return NULL;}
    return (int16_t *)(au.area+PL330_PROGRAM);
}
static int audio_configure(unsigned step){
    au.step=step;
    au.due=channel_deadline(arm_ticks(),hz/40);
    if(es_write(&au.bus,step,au.speaker))return 1;
    audio_end(-1);
    return 0;
}
int board_audio_start(void){
    if(!au.area||au.phase!=AU_IDLE||channel_busy(&au.dma.channel))return 0;
    au.done=0;
    au.phase=AU_SETUP;
    return audio_configure(0);
}
static int audio_irq(unsigned id){
    if(!au.bus.base)return 0;
    if(id==au.bus.irq)return rk_i2c_irq(&au.bus,id);
    if(!au.dma.base)return 0;
    if(id==212){
        if(read32(I2S_BASE+0x18)&2){
            write32(I2S_BASE+0x14,4);
            if(au.phase==AU_RUN)au.underrun=1;
        }
        return 1;
    }
    if(id!=118&&id!=119)return 0;
    if(!pl330_irq(&au.dma))return 1;
    if(au.dma.result<0){
        gic_mask(118);gic_mask(119);
        au.bus.mhz=0;
        au.dma.result=-1;
    }
    write32(I2S_BASE+0x14,4);
    return 1;
}
static void audio_send(void){
    write32(I2S_BASE,0x7200000f); // 16-bit, stereo, I2S
    write32(I2S_BASE+8,0x10003f3f); // TX clock drives 64 bit frames
    write32(I2S_BASE+0x38,0x303); // 12.288 MHz / 4
    write32(I2S_BASE+0x14,4);
    au.due=channel_deadline(arm_ticks(),hz/4);
    if(!pl330_start(&au.dma,au.area,au.area+PL330_PROGRAM,AUDIO_BYTES,I2S_BASE+0x24,0,0,au.due)){
        audio_end(-1);return;
    }
    au.phase=AU_RUN;
    for(unsigned i=0;i<8;i++)write32(I2S_BASE+0x24,0); // prime with silence
    audio_amp_enable(1);
    write32(I2S_BASE+0x14,2);
    write32(I2S_BASE+0x10,0x110);
    write32(I2S_BASE+0x1c,1);
}
static inline int audio_pending(void){
    return au.bus.result||au.underrun||(au.phase==AU_RUN&&au.dma.result)||
           (au.phase==AU_DRAIN&&au.dma.result<0);
}
static void audio_step(void){
    if(!au.due)return;
    uint64_t now=arm_ticks();
    int timeout=(int64_t)(now-au.due)>=0;
    if((au.phase==AU_RUN||au.phase==AU_DRAIN)&&au.dma.result<0){audio_end(-1);return;}
    if(au.phase==AU_RUN){
        if(au.underrun||timeout){audio_end(-1);return;}
        if(au.dma.result){
            au.phase=AU_DRAIN;
            au.due=channel_deadline(now,hz/500);
        }
    }else if(au.phase==AU_DRAIN){
        if(timeout)audio_end((read32(I2S_BASE+12)&63)?-1:1);
    }else if(au.phase==AU_SETTLE){
        if(timeout){au.phase=AU_UNMUTE;audio_configure(ES_STEPS);}
    }else{
        int result=rk_i2c_complete(&au.bus,timeout);
        if(!result)return;
        if(au.phase==AU_CANCEL){au.phase=AU_IDLE;au.due=0;return;}
        if(result<0){audio_end(-1);return;}
        if(au.phase==AU_UNMUTE){audio_send();return;}
        if(au.step+1<ES_STEPS){audio_configure(au.step+1);return;}
        au.phase=AU_SETTLE;
        au.due=channel_deadline(now,hz/10);
    }
}
