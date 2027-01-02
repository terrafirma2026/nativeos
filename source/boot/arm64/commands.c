// Board-specific reports. Transfers use the same parked file task as SFTP.
#include "arguments.h"
#include "platform.h"
#include "services/reports/format.h"
#include "network/host.h"

enum { STATUS=PLATFORM,NET,IRQ,GRAPHICS,SENSORS };
void console_parse(Command *c,const char *line,unsigned n){
    Span s={line,n};
    if(common_args(c,s)){
        if(c->kind==ALL||c->kind==CPU)c->allowed=!c->op;
        return;
    }
    if(IS(s,"gpu"))c->kind=GRAPHICS;
#ifdef BOARD_SENSORS
    else if(IS(s,"sensors"))c->kind=SENSORS;
#endif
    else if(IS(s,"status"))c->kind=STATUS;
    else if(IS(s,"net"))c->kind=NET;
    else if(IS(s,"irq"))c->kind=IRQ;
    else return;
    c->allowed=1;
}
void console_cancel(Command *c){(void)c;}
int console_step(Command *c,const uint8_t *line,unsigned len,uint8_t *out){
    Report text={out,0,8192},*r=&text;
    switch(c->kind){
    case FILES:return file_step(c,line,len,out);
    case MODEL:return model_step(c,line,len,out);
#ifdef BOARD_SENSORS
    case SENSORS:r->n=board_sensor_report(out,r->cap);break;
#endif
    case HELP:
        SAY(MODEL_USAGE "\r\n");
#ifdef BOARD_SENSORS
        SAY("sensors ");
#endif
        SAY("status net irq gpu help exit | cores | core ID status/start/start fir/benchmark/stop | ls cat write save | SFTP");break;
    case ALL:case CPU:
        if(c->arg>=cpu_topology.count||(!c->arg&&c->op)){SAY("Use cores to list available workers.");c->status=2;break;}
        if(c->op&&!arm_work(c->arg,c->op)){SAY("Worker busy or unavailable");c->status=1;break;}
        for(unsigned id=0;id<cpu_topology.count;id++){
            if(c->kind==CPU&&c->arg!=id)continue;
            if(id&&c->kind==ALL)ENDL();
            ArmStats state;
            SAY("Core ");DEC(id);
            if(!id)SAY(" foreground");
            else if(!arm_worker_stats(id,&state)){SAY(" offline");continue;}
            else{
                SAY(state.job?" running":" idle");SAY(" samples ");DEC(state.samples);
                SAY(" value ");DEC(state.value);
            }
            unsigned slot=cpu_topology.location[id].core;
            SAY(" | ");SAY(arm_cpu_model(slot));
            if(arm_cpu[slot].boot_mhz){
                SAY(" | boot ");DEC(arm_cpu[slot].boot_mhz);SAY(" MHz");
            }
        }
        break;
    case STATUS:
        SAY(BOARD_MODEL " | ARM64 | uptime ");DEC(arm_ms()/1000);SAY(" s");
        unsigned temp=arm_temperature();
        if(temp){SAY(" | ");DEC(temp);SAY(" C");}
        break;
    case NET:{
        unsigned ip=arm_address();
        SAY(arm_link_name());SAY(" | ");
        for(int i=24;i>=0;i-=8){DEC((ip>>i)&255);if(i)SAY(".");}
        SAY(" | IPv4 RX ");DEC(net_host.rx);SAY(" TX ");DEC(net_host.tx);
        break;
    }
#ifdef ARM_GICV3
    case GRAPHICS:
        r->n=board_gpu_report(out,r->cap,0);
        break;
    case IRQ:SAY("GICv3 | interrupts ");DEC(foreground_irqs);break;
#else
    case GRAPHICS:SAY("Framebuffer DMA batches ");DEC(pi_display_batches());break;
    case IRQ:SAY("GICv2 | interrupts ");DEC(foreground_irqs);break;
#endif
    case QUIT:SAY("Goodbye");break;
    default:SAY("Unknown command. Type help.");c->status=127;break;
    }
    ENDL();c->len=r->n;return DONE;
}
