// Board-specific reports. Transfers use the same parked file task as SFTP.
#include <string.h>
#include "commands.h"
#include "board.h"
#include "core/cpu/samples.h"
#include "../../services/reports/format.h"
#include "../../network/host.h"

int file_command(const uint8_t *,unsigned,uint8_t *,unsigned *);
unsigned pi_address(void);

enum { UNKNOWN,STATUS,NET,IRQ,HELP,EXIT,CORES,CORE,FILE_OP };
void console_parse(Command *c,const char *s,unsigned n){
    static const char *const names[]={"","status","net","irq","help","exit","cores","core","ls","cat","write","save"};
    for(unsigned i=1;i<sizeof names/sizeof *names;i++){
        size_t k=strlen(names[i]);
        if(i==CORE&&n>=6&&!memcmp(s,"core ",5)&&s[5]>='1'&&s[5]<='3'){
            static const char *const ops[]={" status"," start"," start fir"," benchmark"," stop"};
            c->arg=s[5]-'0';
            for(unsigned j=0;j<=JOB_STOP;j++){
                if((n==6&&!j)||(n-6==strlen(ops[j])&&!memcmp(s+6,ops[j],n-6))){
                    c->kind=CORE;c->op=j;c->allowed=!j;return;
                }
            }
            return;
        }
        if(i==CORE)continue;
        if((n==k||(i>=FILE_OP&&n>k&&s[k]==' '))&&!memcmp(s,names[i],k)){
            c->kind=i;
            c->allowed=i<FILE_OP;
            c->io=c->files=!c->allowed;
            return;
        }
    }
}
void console_cancel(Command *c){(void)c;}
int console_step(Command *c,const uint8_t *line,unsigned len,uint8_t *out){
    Report text={out,0,8192},*r=&text;
    if(c->files){
        int n=file_command(line,len,out,c->state);
        if(!n)return AGAIN;
        c->status=n<0;c->len=n<0?-n:n-1;
        return DONE;
    }
    switch(c->kind){
    case HELP:SAY("status net irq help exit | cores | core ID status/start/start fir/benchmark/stop | ls cat write save | SFTP");break;
    case CORES:case CORE:
        if(c->op&&!pi_work(c->arg,c->op)){SAY("Worker busy or unavailable");c->status=1;break;}
        if(!c->arg)SAY("Core 0 foreground\r\n");
        for(unsigned id=1;id<=3;id++){
            if(c->arg&&c->arg!=id)continue;
            PiStats state;
            SAY("Core ");DEC(id);
            if(!pi_worker_stats(id,&state)){SAY(" offline");}
            else{
                SAY(state.job?" running":" idle");SAY(" samples ");DEC(state.samples);
                SAY(" value ");DEC(state.value);
            }
            if(!c->arg&&id<3)ENDL();
        }
        break;
    case STATUS:
        SAY("Raspberry Pi 4 | ARM64 | uptime ");DEC(pi_ms()/1000);SAY(" s");
        unsigned temp=pi_temperature();
        if(temp){SAY(" | ");DEC(temp);SAY(" C");}
        break;
    case NET:{
        unsigned ip=pi_address();
        SAY("GENET | ");
        for(int i=24;i>=0;i-=8){DEC((ip>>i)&255);if(i)SAY(".");}
        SAY(" | IPv4 RX ");DEC(net_host.rx);SAY(" TX ");DEC(net_host.tx);
        break;
    }
    case IRQ:SAY("GICv2 | interrupts ");DEC(foreground_irqs);break;
    case EXIT:SAY("Goodbye");c->quit=1;break;
    default:SAY("Unknown command. Type help.");c->status=127;break;
    }
    ENDL();c->len=r->n;return DONE;
}
