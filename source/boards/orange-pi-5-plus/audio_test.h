#include "drivers/audio/rk3588.h"

static void codec_irq(unsigned bit){
    assert(i2c7[6]&bit);
    i2c7[7]|=bit;
    assert(audio_irq(356)&&!i2c7[7]);
}
static void codec_write(unsigned reg,unsigned value){
    codec_irq(16);
    assert(i2c7[4]==3&&i2c7[64]==(0x22|(reg<<8)|(value<<16)));
    codec_irq(4);
    assert(!audio_pending());
    codec_irq(32);
    assert(audio_pending());
    audio_step();
}
static void preview(unsigned speaker){
    assert(board_audio_buffer(0,speaker)&&!board_audio_buffer(0,0));
    assert(board_audio_start()&&!board_audio_start());
    for(unsigned i=0;i<ES_STEPS;i++){
        assert(!(gpio3[0]&128)&&!(gpio3[1]&1)&&!dma0[8]);
        codec_write(es_setup[i][0],i+1==ES_STEPS&&speaker?12:es_setup[i][1]);
    }
    assert(au.phase==AU_SETTLE);
    now=au.due-1;audio_step();assert(au.phase==AU_SETTLE);
    now++;audio_step();
    codec_write(0x19,0x20);
    assert(au.phase==AU_RUN&&dma0[64]==7&&dma0[8]==1&&sai[4]==0x110&&sai[7]==1);
    assert(!!(gpio3[0]&128)==!speaker&&(gpio3[1]&1)==speaker);
    assert(dma0[0xd0c/4]==(uintptr_t)au.area&&cru[0x364/4]==((512u<<16)|12375));
    assert(audio_irq(118)&&!audio_pending()&&audio_routes==15);
}
static void mic_begin(unsigned jack){
    assert(board_audio_buffer(1,jack)&&board_audio_start()&&!board_audio_buffer(0,0));
    for(unsigned i=0;i<ES_RX_STEPS;i++){
        assert(!(gpio3[0]&128)&&!(gpio3[1]&1)&&!dma0[8]);
        unsigned reg=es_input[i][0],value=es_input[i][1];
        if(reg==10)value=jack?0:0xf0;
        if(reg==11)value=jack?2:0x82;
        codec_write(reg,value);
    }
    assert(au.phase==AU_SETTLE&&au.adc);
    now=au.due;audio_step();
    codec_write(15,0);
    assert(au.phase==AU_RUN&&dma0[64]==7&&dma0[8]==1&&sai[4]==0x010f0000&&sai[7]==3);
    assert(sai[5]==0x20000&&sai[1]==0x01c8000f&&cru[0x36c/4]==cru[0x364/4]);
    assert(!(gpio3[0]&128)&&!(gpio3[1]&1));
}
static void mic_end(void){
    assert(au.phase==AU_OFF&&!sai[4]&&!sai[7]&&!dma0[64]&&au.area);
    codec_write(3,255);
    assert(au.phase==AU_IDLE&&!au.area&&!au.due&&!dma0[8]&&!channel_busy(&au.dma.channel));
}
static void check_mics(const void *dt){
    int node=fdt_path_offset(dt,"/i2s@fe470000");
    unsigned gates=cru[0x81c/4];
    au.dma.requests=1;
    assert(!audio_inputs(dt,node));
    au.dma.requests=3;
    cru[0xa1c/4]=0x400;
    assert(!audio_inputs(dt,node)&&!board_audio_buffer(1,0));
    cru[0xa1c/4]=0;
    drop_pad=0xfd7c036c;
    assert(!board_audio_buffer(1,0)&&!au.rx_pins&&cru[0x81c/4]==gates);
    drop_pad=0;
    for(unsigned jack=0;jack<2;jack++){
        mic_begin(jack);
        int16_t *samples=(int16_t *)(au.area+PL330_PROGRAM);
        memset(samples,0,RX_BYTES);
        samples[RX_BYTES/4-1]=16384;
        samples[RX_BYTES/2-1]=-32768;
        for(unsigned i=0;i<64;i++){
            now+=42667;
            dma0[0x404/4]=(uintptr_t)samples+((i&1)?(i&2?0:RX_BYTES):RX_BYTES/2);
            dma0[9]=dma0[10]=1;
            assert(audio_irq(118)&&audio_pending());
            audio_step();
            assert(au.scanned==RX_SLICE&&audio_pending()&&!board_audio_result());
            if(!i){
                // A new DMA period replaces a partial reading.
                dma0[9]=dma0[10]=1;assert(audio_irq(118));audio_step();
                assert(au.scanned==RX_SLICE);
            }
            for(unsigned n=RX_SLICE;n<RX_SAMPLES;n+=RX_SLICE)audio_step();
            assert(board_audio_result()==2&&board_audio_peak()==(i&1?100:50)&&!board_audio_result());
            assert(!audio_pending()&&au.due==now+hz/4&&au.dma.channel.end==au.due);
        }
        board_audio_stop();mic_end();
    }
    mic_begin(0);dma0[0x404/4]=(uintptr_t)au.area+PL330_PROGRAM;
    dma0[9]=dma0[10]=1;assert(audio_irq(118));audio_step();
    assert(au.scanned==RX_SLICE);
    board_audio_stop();assert(!au.scanned&&!audio_pending());mic_end();
    mic_begin(0);sai[6]=0x20000;assert(audio_irq(212));audio_step();
    assert(board_audio_result()<0);mic_end();
    mic_begin(1);now=au.due;audio_step();
    assert(board_audio_result()<0);mic_end();
    mic_begin(0);dma0[0x404/4]=0;dma0[9]=dma0[10]=1;assert(audio_irq(118));audio_step();
    assert(board_audio_result()<0);mic_end();
    assert(board_audio_buffer(1,0)&&board_audio_start());
    for(unsigned i=0;i<ES_RX_STEPS-1;i++)codec_write(es_input[i][0],es_input[i][1]);
    board_audio_stop();assert(au.phase==AU_CANCEL);
    codec_write(3,0);assert(au.phase==AU_OFF);
    codec_write(3,255);assert(!au.area&&au.phase==AU_IDLE);
    puts("PASS onboard and jack microphone routing, 128 DMA periods, power down, overrun and missed IRQ");
}
static void check_audio(const void *dt){
    unsigned count=arm_count;
    uint64_t time=now,rate=hz;
#define SAVE(a) uint32_t was_##a[sizeof a/4];memcpy(was_##a,a,sizeof a);memset(a,0,sizeof a)
    SAVE(pmu);SAVE(cru);SAVE(gpio);SAVE(pads);SAVE(gpio3);SAVE(grf);
#undef SAVE
    rk_resources(dt);
    now=1;hz=1000000;
    pmu[0x290/4]=1<<19;
    cru[0x280/4]=4;cru[0x1c0/4]=99;cru[0x1c4/4]=2;cru[0x1d8/4]=1<<15;
    cru[0x81c/4]=0xf1;cru[0x828/4]=16384|32;cru[0x82c/4]=64;
    memset(i2c7,0,sizeof i2c7);
    memset(dma0,0,sizeof dma0);
    memset(sai,0,sizeof sai);
    dma0[0xfe0/4]=0x30;dma0[0xfe4/4]=0x13;dma0[0xfe8/4]=0x24;
    dma0[0xe00/4]=0x1f071;dma0[0xe0c/4]=1;dma0[0xe10/4]=3;dma0[0xe14/4]=(15<<20)|3;
    struct {uint32_t *reg,bit;} denied[]={
        {pmu+0x290/4,1<<19},{cru+0xa1c/4,16},{cru+0xa28/4,32},{cru+0xa2c/4,64},
        {dma0+0xe10/4,1},{dma0+0xe0c/4,1},{dma0+66,1},{sai+7,1},{i2c7,1},{gpio+3,256}
    };
    for(unsigned i=0;i<=sizeof denied/sizeof *denied;i++){
        if(!i)route_fail=1;else *denied[i-1].reg^=denied[i-1].bit;
        audio_attach(dt);
        assert(!board_audio_ready()&&!audio_routes&&!au.dma.base);
        assert(cru[0x81c/4]==0xf1&&cru[0x828/4]==(16384|32)&&cru[0x82c/4]==64);
        if(!i)route_fail=0;else *denied[i-1].reg^=denied[i-1].bit;
        arm_count=count;
    }
    audio_attach(dt);
    assert(arm_count==count+3&&audio_routes==15&&board_audio_ready());
    assert(board_audio_inputs()==3);
    assert(!board_audio_buffer(0,2)&&!board_audio_start());
    gpio3[0]=128;assert(!board_audio_buffer(0,0));gpio3[0]=0;
    drop_pad=0xfd7c0364;assert(!board_audio_buffer(0,0));drop_pad=0;
    assert(!gpio3[2]&&!gpio3[3]&&!au.pins);
    assert(board_audio_buffer(0,1)&&board_audio_start());
    codec_irq(16);board_audio_stop();
    assert(!au.area&&au.phase==AU_CANCEL&&!board_audio_buffer(0,1));
    codec_irq(4);codec_irq(32);audio_step();
    assert(au.phase==AU_IDLE&&!board_audio_result());
    assert(board_audio_buffer(0,0)&&board_audio_start());
    codec_irq(64);codec_irq(32);audio_step();
    assert(board_audio_result()<0&&!au.area&&!dma0[8]);
    for(unsigned i=0;i<2;i++){
        preview(i);
        dma0[64]=0;dma0[9]=dma0[10]=1;
        assert(audio_irq(118)&&audio_pending());
        audio_step();
        assert(au.phase==AU_DRAIN&&au.area&&!board_audio_result());
        now=au.due;audio_step();
        assert(!au.area&&board_audio_result()==1&&!sai[7]&&!sai[4]&&!dma0[8]);
        assert(!(gpio3[0]&128)&&!(gpio3[1]&1));
        board_audio_stop();
    }
    check_gpio(dt);
    check_mics(dt);
    preview(1);board_audio_stop();
    assert(!au.area&&!board_audio_result()&&!dma0[64]);
    preview(0);sai[6]=2;assert(audio_irq(212));audio_step();
    assert(!au.area&&board_audio_result()<0&&!dma0[64]);
    preview(1);now=au.due;audio_step();
    assert(!au.area&&board_audio_result()<0&&!dma0[64]);
    assert(board_audio_buffer(0,0)&&board_audio_start());
    now=au.due;audio_step();
    assert(!au.area&&board_audio_result()<0&&!board_audio_ready()&&audio_routes==7);
    // Simulate a reset, then fault an active transfer. KILL alone does
    // not give the caller permission to reuse the channel or its pages.
    memset(&au,0,sizeof au);
    arm_count=count;audio_routes=0;
    audio_attach(dt);preview(0);
    dma0[13]=1;
    assert(audio_irq(119)&&audio_pending()&&audio_routes==12);
    audio_step();
    assert(!board_audio_ready()&&board_audio_result()<0&&au.area&&channel_draining(&au.dma.channel));
    assert(!board_audio_buffer(0,0));
    dma0[13]=0;
    arm_dma_free(au.area);
    memset(&au,0,sizeof au);
    audio_routes=0;arm_count=count;now=time;hz=rate;
#define RESTORE(a) memcpy(a,was_##a,sizeof a)
    RESTORE(pmu);RESTORE(cru);RESTORE(gpio);RESTORE(pads);RESTORE(gpio3);RESTORE(grf);
#undef RESTORE
    puts("PASS ES8388 / I2S0 / PL330 routing, playback, drain, cancel, fault and timeout");
}
