// The analog codec and PL330 channel share one direction at a time.
// Device interrupts signal work. Only the foreground owns DMA pages.
#include "pcm.h"
#include "drivers/dma/pl330.h"
#include "es8388.h"
enum { I2S_BASE=BOARD_AUDIO_CONTROLLER, DMA_BASE=0xfea10000u, AUDIO_BYTES=4*BOARD_AUDIO_FRAMES,
       RX_SAMPLES=4096, RX_SLICE=256, RX_BYTES=2*RX_SAMPLES*sizeof(int16_t) };
enum { AU_IDLE,AU_SETUP,AU_SETTLE,AU_UNMUTE,AU_RUN,AU_DRAIN,AU_CANCEL,AU_OFF };
static struct {
    RkI2c bus;
    Pl330 dma;
    uint64_t due;
    uint8_t *area;
    unsigned slot,step,pins,rx_pins,inputs,input,route,adc;
    unsigned half,scanned,maximum,peak;
    int done;
    volatile unsigned phase,xrun,fault;
} au;
#include "rk3588_wiring.h"
int board_audio_ready(void){return au.bus.mhz&&!au.fault&&!channel_draining(&au.dma.channel);}
unsigned board_audio_inputs(void){return board_audio_ready()?au.inputs:0;}
int board_audio_result(void){return au.done;}
unsigned board_audio_peak(void){
    if(au.done==2)au.done=0;
    return au.peak;
}
static void audio_amp_enable(int on){
    uintptr_t port=rk_gpio(3)+(au.route?4:0);
    unsigned bit=au.route?1:128;
    rk_bits(port,bit,on?bit:0);
}
static void audio_release(void){
    if(au.input&&channel_live(&au.dma.channel)&&!pl330_end(&au.dma,1))au.done=-1;
    if(au.area&&!channel_busy(&au.dma.channel)){
        arm_dma_free(au.area);
        au.area=NULL;
    }
    au.phase=AU_IDLE;
    au.due=0;
}
static void audio_power_down(void){
    if(au.adc){
        au.adc=0;
        au.phase=AU_OFF;
        au.due=channel_deadline(arm_ticks(),hz/40);
        if(rk_i2c_write8(&au.bus,ES_ADDR,3,0xff))return;
        au.done=-1;
    }
    audio_release();
}
static void audio_end(int status){
    if(au.phase==AU_CANCEL||au.phase==AU_OFF)return;
    if(au.pins&&!au.input)audio_amp_enable(0);
    if(au.phase==AU_RUN||au.phase==AU_DRAIN){
        write32(I2S_BASE+0x14,0x40004);
        write32(I2S_BASE+0x10,0);
        write32(I2S_BASE+0x1c,0);
        // Stop both synchronous clocks before releasing the ring. The ADC
        // power-down acknowledgement gives KILL time to quiesce.
        if(au.input)pl330_halt(&au.dma);
        else if(!pl330_end(&au.dma,status<=0))status=-1;
        write32(I2S_BASE+0x20,au.input?3:1);
    }
    au.xrun=au.peak=au.scanned=0;
    au.done=status;
    if(au.bus.phase||au.bus.result){
        au.phase=AU_CANCEL;
        if(au.area){arm_dma_free(au.area);au.area=NULL;}
    }else audio_power_down();
}
void board_audio_stop(void){
    if(au.phase!=AU_IDLE||au.area)audio_end(0);
    au.done=0;
}
int16_t *board_audio_buffer(unsigned input,unsigned route){
    if(!board_audio_ready()||route>1||(input&&!(au.inputs&(1u<<route)))||
       au.phase!=AU_IDLE||au.area||!rk_powered(RK_AUDIO)||!rk_clocks(7,17)||
       !audio_idle()||!audio_pins()||!rk_clocks(7,0xf1)||(input&&!audio_rx_pins()))return NULL;
    au.route=route;
    au.input=input;
    unsigned pages=((input?RX_BYTES:AUDIO_BYTES)+PL330_PROGRAM+4095)/4096;
    au.area=arm_dma_pages(au.slot,pages);
    if(!au.area)return NULL;
    if(!dma_span32(au.area,pages*4096)){audio_end(0);return NULL;}
    return (int16_t *)(au.area+PL330_PROGRAM);
}
static int audio_configure(unsigned step){
    au.step=step;
    au.due=channel_deadline(arm_ticks(),hz/40);
    if(es_write(&au.bus,step,au.input,au.route)){
        if(au.input&&step==ES_RX_STEPS-1)au.adc=1;
        return 1;
    }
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
        if(read32(I2S_BASE+0x18)&(au.input?0x20000:2)){
            write32(I2S_BASE+0x14,0x40004);
            if(au.phase==AU_RUN)au.xrun=1;
        }
        return 1;
    }
    if(id!=118&&id!=119)return 0;
    if(!pl330_irq(&au.dma))return 1;
    if(au.dma.result<0){
        gic_mask(118);gic_mask(119);
        au.fault=1;
    }
    if(!au.input||au.fault)write32(I2S_BASE+0x14,0x40004);
    return 1;
}
static void audio_transfer(void){
    write32(I2S_BASE,0x7200000f); // 16-bit, stereo, I2S
    write32(I2S_BASE+8,0x10003f3f); // TX clock drives 64 bit frames
    write32(I2S_BASE+0x38,0x303); // 12.288 MHz / 4
    write32(I2S_BASE+0x14,0x40004);
    au.due=channel_deadline(arm_ticks(),hz/4);
    if(au.input){
        write32(I2S_BASE+4,0x01c8000f); // SDI0, 16-bit stereo
        if(!pl330_start(&au.dma,au.area,au.area+PL330_PROGRAM,RX_BYTES,
                        I2S_BASE+0x28,1,PL330_RX_RING,au.due)){audio_end(-1);return;}
        au.phase=AU_RUN;
        write32(I2S_BASE+0x14,0x20000);
        write32(I2S_BASE+0x10,0x010f0000);
        write32(I2S_BASE+0x1c,3);
        return;
    }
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
static void audio_meter(uint64_t now){
    const uint8_t *base=au.area+PL330_PROGRAM;
    if(au.dma.result){
        int half=pl330_period(&au.dma,base,RX_BYTES);
        if(half<0){audio_end(-1);return;}
        au.half=half;
        au.maximum=au.scanned=0;
        au.due=channel_deadline(now,hz/4);
        channel_arm(&au.dma.channel,au.due);
    }
    // One bounded slice per turn. A newer period supersedes unfinished work.
    const volatile int16_t *data=(const volatile int16_t *)base+au.half*RX_SAMPLES;
    unsigned peak=pcm_peak(data+au.scanned,RX_SLICE);
    if(peak>au.maximum)au.maximum=peak;
    if((au.scanned+=RX_SLICE)==RX_SAMPLES){
        au.scanned=0;
        if(pl330_period_valid(&au.dma)){au.peak=au.maximum;au.done=2;}
    }
}
static inline int audio_pending(void){
    return au.bus.result||au.xrun||au.scanned||(au.phase==AU_RUN&&au.dma.result)||
           (au.phase==AU_DRAIN&&au.dma.result<0);
}
static void audio_step(void){
    if(!au.due)return;
    uint64_t now=arm_ticks();
    int timeout=(int64_t)(now-au.due)>=0;
    if((au.phase==AU_RUN||au.phase==AU_DRAIN)&&au.dma.result<0){audio_end(-1);return;}
    if(au.phase==AU_RUN){
        if(au.xrun||timeout){audio_end(-1);return;}
        if(au.dma.result||au.scanned){
            if(au.input){audio_meter(now);return;}
            au.phase=AU_DRAIN;
            au.due=channel_deadline(now,hz/500);
        }
    }else if(au.phase==AU_DRAIN){
        if(timeout)audio_end((read32(I2S_BASE+12)&63)?-1:1);
    }else if(au.phase==AU_SETTLE){
        if(timeout){au.phase=AU_UNMUTE;audio_configure(au.input?ES_RX_STEPS:ES_STEPS);}
    }else{
        int result=rk_i2c_complete(&au.bus,timeout);
        if(!result)return;
        if(au.phase==AU_CANCEL){audio_power_down();return;}
        if(au.phase==AU_OFF){
            if(result<0)au.done=-1;
            audio_release();
            return;
        }
        if(result<0){audio_end(-1);return;}
        if(au.phase==AU_UNMUTE){audio_transfer();return;}
        if(au.step+1<(au.input?ES_RX_STEPS:ES_STEPS)){audio_configure(au.step+1);return;}
        au.phase=AU_SETTLE;
        au.due=channel_deadline(now,hz/10);
    }
}
