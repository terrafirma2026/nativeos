#include "drivers/board/rk3588_led.h"
static unsigned samples;
static void sample_peer(void){samples++;}
static void check_gpio(const void *dt){
    unsigned count=arm_count,redraws=changed;
    uint64_t time=now;
    // Neither an unknown GPIO version nor a remuxed pin may be claimed.
    led_attach(dt);assert(!led_port);
    gpio3[0x78/4]=0x0101157c;
    pads[0x8064/4]=256;led_attach(dt);assert(!led_port);pads[0x8064/4]=0;
    // A live neighbour must survive every activity update, even if the
    // GPIO direction change fails part way through attachment.
    gpio3[0]=192;
    gpio3[4]=64;led_attach(dt);assert(!led_port&&gpio3[0]==192);
    gpio3[4]=0;drop_pad=0xfec40008;
    led_attach(dt);assert(!led_port&&gpio3[0]==192);
    drop_pad=0;led_attach(dt);
    assert(led_port&&arm_count==count+1&&gpio3[0]==128&&(gpio3[2]&192)==192);
    for(unsigned i=0;i<1024;i++){
        rk_activity(1);assert(gpio3[0]==192);
        rk_activity(0);assert(gpio3[0]==128);
    }
    led_port=0;gpio3[0]=0;gpio3[2]&=~64u;arm_count=count;

    enum { HP=1<<27,VIDEO=1<<22 };
    gpio[0x78/4]=0x0101157c;
    gpio[4]=1;jack_attach(dt);
    assert(!jack.sample&&!senses&&!sense_routes);
    gpio[4]=0;
    RkSense peer={0};
    assert(rk_sense_start(&peer,22,sample_peer)&&sense_routes==1);
    gpio[5]|=1;jack_attach(dt);gpio[5]&=~1u;
    assert(!jack.sample&&sense_routes==1&&gpio[5]==64);
    jack_attach(dt);jack_attach(dt);
    assert(jack.sample&&sense_routes==1&&edges[1].pins==(HP|VIDEO));
    assert(strstr(board_headphones(),"(out)")&&!board_audio_buffer(0,0));
    gpio[0x50/4]=HP|VIDEO;
    assert(!rk_sense_irq(313)&&rk_sense_irq(310)&&!gpio[0x50/4]);
    assert(gpio[7]==((HP|VIDEO)>>16)&&sense_due==now+50000);
    gpio[0x70/4]=HP;
    now+=49999;rk_sense_step();assert(!samples&&jack_empty);
    now++;rk_sense_step();
    assert(samples==1&&!jack_empty&&!sense_due&&!gpio[7]&&!strcmp(board_headphones(),"Headphones"));
    preview(0);
    gpio[0x50/4]=HP;gpio[0x70/4]=0;
    assert(rk_sense_irq(310)&&gpio[7]==HP>>16);
    now+=10000;gpio[0x50/4]=VIDEO;
    assert(rk_sense_irq(310));
    now+=40000;rk_sense_step();
    assert(jack_empty&&samples==1&&sense_due==now+10000&&gpio[7]==64);
    assert(board_audio_result()<0&&!dma0[64]&&!au.area&&!(gpio3[0]&128)&&!(gpio3[1]&1));
    now=sense_due;rk_sense_step();assert(!sense_due&&!gpio[7]&&samples==2);
    preview(1);
    gpio[0x50/4]=HP;gpio[0x70/4]=HP;
    assert(rk_sense_irq(310));now=sense_due;rk_sense_step();
    assert(!jack_empty&&samples==2&&au.phase==AU_RUN&&(gpio3[1]&1));
    board_audio_stop();
    for(unsigned step=0;step<1024;step++){
        unsigned pending=step%3==0?HP:step%3==1?VIDEO:HP|VIDEO;
        gpio[0x70/4]^=pending;
        gpio[0x50/4]=pending;
        unsigned prior=samples;
        assert(rk_sense_irq(310)&&!gpio[0x50/4]&&gpio[7]==pending>>16);
        now=sense_due;rk_sense_step();
        assert(!sense_due&&!gpio[7]&&samples==prior+!!(pending&VIDEO));
        assert(jack_empty==!(gpio[0x70/4]&HP));
    }
    senses=NULL;jack_empty=0;jack=(RkSense){0};memset(edges,0,sizeof edges);memset(gpio,0,sizeof gpio);
    sense_routes=samples=0;changed=redraws;now=time;
    puts("PASS GPIO shared HDMI and jack IRQ, independent debounce, unplug, amplifier and activity LED");
}
