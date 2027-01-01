// The sound router owns one onboard stream. Each route selects its PL330.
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
#include "rk3588_hdmi.h"
#include "rk3588_hdmi_tx.h"
static inline int audio_hdmi(void){return au.route>=BOARD_HDMI_ROUTE;}
static inline uintptr_t audio_port(void){return audio_hdmi()?hai.port:I2S_BASE;}
static inline Pl330 *audio_dma(void){return audio_hdmi()?&hai.dma:&au.dma;}
int board_audio_ready(void){return au.bus.mhz&&!au.fault&&!channel_draining(&au.dma.channel);}
unsigned board_audio_inputs(void){
    return (board_audio_ready()?au.inputs:0)|(rx.audio?1u<<BOARD_HDMI_ROUTE:0);
}
int board_audio_result(void){
    return au.phase==AU_OFF&&au.done==1?0:au.done;
}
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
    Pl330 *d=audio_dma();
    if(channel_live(&d->channel)&&!pl330_end(d,au.input||au.done<=0))au.done=-1;
    if(audio_hdmi()&&hai.dma.base){
        gic_route(hai.irq,0);gic_route(123,0);gic_route(122,0);
        if(!au.input)hdmi_tx_close(hdmi_out());
        if(channel_busy(&d->channel)){
            // A failed DMAC2 stop cannot return pages to the allocator,
            // but it must not prevent the independent DMAC0 from running.
            rx.audio=hai.outputs=0;hai.fenced=au.area;au.area=NULL;
        }else hdmi_audio_restore();
    }
    if(au.area&&!channel_busy(&d->channel)){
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
    if(audio_hdmi()){
        au.done=status;au.xrun=au.peak=au.scanned=0;
        if(au.phase==AU_IDLE){audio_release();return;}
        if(au.input){
            rx_write(0x464,0);
            rx_set(0x24,HDMI_AUDIO_EN,0);
            rx_set(0x480,2,0);
        }
        write32(hai.port+0x14,0x40004);
        write32(hai.port+0x10,0);
        write32(hai.port+0x1c,0);
        if(au.input||status<=0)pl330_halt(&hai.dma);
        write32(hai.port+0x20,au.input?2:1);
        au.phase=AU_OFF;
        au.due=channel_deadline(arm_ticks(),hz/1000);
        return;
    }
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
#include "rk3588_jack.h"
void board_audio_stop(void){
    if(au.phase!=AU_IDLE||au.area)audio_end(0);
    au.done=0;
}
int16_t *board_audio_buffer(unsigned input,unsigned route){
    if(au.phase!=AU_IDLE||au.area||route>BOARD_HDMI_ROUTE+!input)return NULL;
    if(route>=BOARD_HDMI_ROUTE){
        if(input){
            if(!rx.audio||!hdmi_audio_live())return NULL;
        }else{
            unsigned i=route-BOARD_HDMI_ROUTE;
            if(!(hai.outputs&(1u<<i)))return NULL;
            hai.sink=arm_ports[i].sink;
            if(!hdmi_tx_live(i))return NULL;
        }
    }else if((!input&&!route&&jack_empty)||!board_audio_ready()||(input&&!(au.inputs&(1u<<route)))||
       !rk_powered(RK_AUDIO)||!rk_clocks(7,17)||
       !audio_idle()||!audio_pins()||!rk_clocks(7,0xf1)||(input&&!audio_rx_pins()))return NULL;
    au.route=route;
    au.input=input;
    unsigned pages=((input?RX_BYTES:AUDIO_BYTES)+PL330_PROGRAM+4095)/4096;
    au.area=arm_dma_pages(audio_hdmi()?hai.slot:au.slot,pages);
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
static void audio_transfer(void);
int board_audio_start(void){
    if(!au.area||au.phase!=AU_IDLE||channel_busy(&audio_dma()->channel))return 0;
    au.done=0;
    if(audio_hdmi()){
        if(au.input)return hdmi_audio_open();
        if(!hdmi_tx_open(hdmi_out()))return 0;
        au.phase=AU_SETUP;
        audio_transfer();
        return au.phase==AU_RUN;
    }
    if(!au.input&&!au.route&&jack_empty)return 0;
    au.phase=AU_SETUP;
    return audio_configure(0);
}
static int audio_irq(unsigned id){
    if(hai.dma.base&&!hai.fenced&&(id==122||id==123||id==hai.irq)){
        if(id==hai.irq){
            if(read32(hai.port+0x18)&(au.input?0x20000:2)){
                write32(hai.port+0x14,0x40004);
                if(au.phase==AU_RUN)au.xrun=1;
            }
        }else if(pl330_irq(&hai.dma)){
            if(hai.dma.result<0){gic_mask(122);gic_mask(123);}
            if(!au.input||hai.dma.result<0)write32(hai.port+0x14,0x40004);
        }
        return 1;
    }
    if(!au.bus.base)return 0;
    if(id==au.bus.irq)return rk_i2c_irq(&au.bus,id);
    if(!au.dma.base)return 0;
    if(id==212){
        if(read32(I2S_BASE+0x18)&(au.input?0x20000:2)){
            write32(I2S_BASE+0x14,0x40004);
            if(!audio_hdmi()&&au.phase==AU_RUN)au.xrun=1;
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
static void audio_receive(uintptr_t port,unsigned request){
    write32(port+4,0x01c8000f); // SDI0, 16-bit stereo
    if(!pl330_start(audio_dma(),au.area,au.area+PL330_PROGRAM,RX_BYTES,
                    port+0x28,request,PL330_RX_RING,au.due)){audio_end(-1);return;}
    au.phase=AU_RUN;
    write32(port+0x14,0x20000);
    write32(port+0x10,0x010f0000);
    write32(port+0x1c,audio_hdmi()?2:3);
}
static void audio_transfer(void){
    au.due=channel_deadline(arm_ticks(),hz/4);
    if(audio_hdmi()&&au.input){
        rx_write(0x464,0);
        rx_write(0x468,128);
        rx_write(0x46c,0x200160);
        rx_write(0x470,0x80178);
        write32(SA7+8,0x08003f3f); // 64-bit frames, RX consumes external clocks
        write32(SA7+0x14,0x40004);
        audio_receive(SA7,HDMI_RX_REQ);
        if(au.phase==AU_RUN){
            rx_set(0x480,2,2);
            rx_set(0x24,HDMI_AUDIO_EN,HDMI_AUDIO_EN);
        }
        return;
    }
    uintptr_t port=audio_port();
    write32(port,0x7200000f); // 16-bit, stereo, I2S
    write32(port+8,0x10003f3f); // TX clock drives 64 bit frames
    write32(port+0x38,audio_hdmi()?0x101:0x303); // BCLK = 3.072 MHz
    write32(port+0x14,0x40004);
    if(au.input){audio_receive(port,1);return;}
    if(!pl330_start(audio_dma(),au.area,au.area+PL330_PROGRAM,AUDIO_BYTES,port+0x24,audio_hdmi()?hai.request:0,PL330_TX,au.due)){
        audio_end(-1);return;
    }
    au.phase=AU_RUN;
    for(unsigned i=0;i<8;i++)write32(port+0x24,0); // prime with silence
    if(!audio_hdmi())audio_amp_enable(1);
    write32(port+0x14,2);
    write32(port+0x10,0x110);
    write32(port+0x1c,1);
}
static void audio_meter(uint64_t now){
    const uint8_t *base=au.area+PL330_PROGRAM;
    Pl330 *dma=audio_dma();
    if(dma->result){
        if(audio_hdmi()&&!hdmi_audio_period()){audio_end(-1);return;}
        int half=pl330_period(dma,base,RX_BYTES);
        if(half<0){audio_end(-1);return;}
        au.half=half;
        au.maximum=au.scanned=0;
        au.due=channel_deadline(now,hz/4);
        channel_arm(&dma->channel,au.due);
    }
    // One bounded slice per turn. A newer period supersedes unfinished work.
    const volatile int16_t *data=(const volatile int16_t *)base+au.half*RX_SAMPLES;
    unsigned peak=pcm_peak(data+au.scanned,RX_SLICE);
    if(peak>au.maximum)au.maximum=peak;
    if((au.scanned+=RX_SLICE)==RX_SAMPLES){
        au.scanned=0;
        if(pl330_period_valid(dma)){au.peak=au.maximum;au.done=2;}
    }
}
static inline int audio_pending(void){
    return au.bus.result||au.xrun||au.scanned||(au.phase==AU_RUN&&audio_dma()->result)||
           (au.phase==AU_DRAIN&&audio_dma()->result<0);
}
static void audio_step(void){
    if(!au.due)return;
    uint64_t now=arm_ticks();
    int timeout=(int64_t)(now-au.due)>=0;
    if(audio_hdmi()){
        if(au.phase==AU_OFF){if(timeout)audio_release();return;}
        if(au.input?!hdmi_audio_live():!hdmi_tx_live(hdmi_out())){audio_end(-1);return;}
        if(au.phase==AU_SETTLE){if(timeout)audio_transfer();return;}
    }
    if((au.phase==AU_RUN||au.phase==AU_DRAIN)&&audio_dma()->result<0){audio_end(-1);return;}
    if(au.phase==AU_RUN){
        if(au.xrun||timeout){audio_end(-1);return;}
        if(audio_dma()->result||au.scanned){
            if(au.input){audio_meter(now);return;}
            au.phase=AU_DRAIN;
            au.due=channel_deadline(now,hz/500);
        }
    }else if(au.phase==AU_DRAIN){
        if(timeout)audio_end((read32(audio_port()+12)&63)?-1:1);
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
