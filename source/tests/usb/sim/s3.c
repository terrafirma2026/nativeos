// QEMU PIO fixture only. No ROM, flash, physical pins or host input APIs.
// Two builds share the same endpoint-zero and framed UART code.
#include "fixture.h"
#include "drivers/usb/external/wire.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define D(o) REG(0x60080000u+(o))
#define IN(e,o) D(0x900+32*(e)+(o))
#define OUT(e,o) D(0xb00+32*(e)+(o))
#define FIFO(e) D(0x1000+4096*(e))
#define UART(o) REG(0x60000000u+(o))
#define ARM 0x84008000u
// ELF entry bypasses the ROM. Leave exception mode before C uses Xtensa LOOP.
__asm__(".text\n.align 4\n.literal .Lsp,0x3fce0000\n.global _start\n_start:\n"
        " l32r a1,.Lsp\n movi a2,15\n wsr.ps a2\n rsync\n call0 run\n");
static const uint8_t upstream[]={18,1,0,2,0,0,0,64,0xfe,0xca,1,0xee,0,1,0,0,0,1};
static const uint8_t transport[]={9,2,38,0,1,1,0,128,50,9,4,0,0,2,255,0xec,1,0,
                                  6,0x24,'X','U','D','C',7,5,1,2,64,0,0,7,5,129,2,64,0,0};
static const uint8_t *cfg;
static uint8_t configured,serial[XU_FRAME],usb[XU_FRAME],pending[3];
static unsigned su,used,read_id,zlp;
static uint8_t control[8+XU_PACKET],control_id,waiting,remaining;
static uint8_t alternate,changing;
static void send_link(const uint8_t *p,unsigned n){
    for(unsigned i=0;i<n;i++)UART(0)=p[i];
}
static void reply(unsigned op,unsigned ep,unsigned id,const uint8_t *v,unsigned n){
    uint8_t header[]={op|XU_ACK,ep,id,n};
    send_link(header,4);send_link(v,n);
}
static void arm(unsigned ep){
    OUT(ep,16)=ep?(1u<<19)|64:(3u<<29)|(1u<<19)|64;
    OUT(ep,0)=ARM|(ep?((alternate?1u:2u)<<18)|64:0);
}
static void tx(unsigned ep,const uint8_t *data,unsigned len){
    IN(ep,8)=1;
    IN(ep,16)=((len?(len+63)/64:1)<<19)|len;
    IN(ep,0)=ARM|(ep<<22)|(ep==2?(3u<<18)|3:ep?((alternate?1u:2u)<<18)|64:0);
    for(unsigned i=0;i<len;i+=4){
        uint32_t w=0;
        for(unsigned j=0;j<4&&i+j<len;j++)w|=(uint32_t)data[i+j]<<(8*j);
        FIFO(ep)=w;
    }
}
static void forward_setup(void){
    if(!++control_id)++control_id;
    waiting=control_id;
    uint8_t h[]={XU_SETUP,0,waiting,8+((control[0]&128)?0:control[6])};
    send_link(h,4);send_link(control,h[3]);
}
static void setup(const uint8_t *p){
    const uint8_t *src=0;
    unsigned size=0,n=p[6]+256*p[7];
    waiting=remaining=changing=0;
    if(!FRONT&&cfg==sim_iso&&p[0]==1&&p[1]==11){
        if(!configured||p[2]>1||p[3]||p[4]||p[5]||n){IN(0,0)=1<<21;return;}
        if(!++control_id)++control_id;
        waiting=control_id;changing=1+p[2];
        uint8_t msg[]={XU_ALT,0,waiting,2,0,p[2]};
        send_link(msg,sizeof msg);return;
    }
    if(!FRONT&&(((p[0]&96)&&(cfg!=sim_config||p[4]!=1))||
       (p[1]==6&&(cfg==sim_vendor_config||(p[3]!=1&&p[3]!=2&&p[3]!=34))))){
        if(!(p[0]&128)&&n>XU_PACKET){IN(0,0)=1<<21;return;}
        for(unsigned i=0;i<8;i++)control[i]=p[i];
        if(!(p[0]&128)&&n)remaining=n;
        else forward_setup();
        return;
    }
    if(p[1]==6){
        if(p[3]==1){src=FRONT?upstream:sim_device;size=18;}
        if(p[3]==2){src=FRONT?transport:cfg;size=src[2];}
        if(!FRONT&&p[3]==34){src=sim_report;size=sizeof sim_report;}
    }else if(p[1]==9&&!p[0]){
        configured=p[2];
        if(FRONT&&configured)arm(1);
        if(!FRONT&&configured&&pending[0]){
            reply(XU_CONNECT,0,pending[0],&configured,1);pending[0]=0;
        }
    }else if(p[1]==8){src=&configured;size=1;}
    else if(p[1]==5)D(0x800)=3|(p[2]<<4);
    else if(p[1]!=10&&p[1]!=11){IN(0,0)=1<<21;return;}
    if(n&&!src){IN(0,0)=1<<21;return;}
    tx(0,src,n<size?n:size);
}
static void on_frame(uint8_t *p,unsigned n){
    if(!xu_valid(p,n))return;
    if(FRONT){zlp=n==XU_PACKET;tx(1,p,n);return;}
    unsigned op=p[0],a=p[1],id=p[2],len=p[3];
    const uint8_t *v=p+4;
    static const uint8_t caps[]={'X','U','D','C',1,14,6,0,2,0,XU_CAP_CONTROL|XU_CAP_ALT};
    if(op==XU_HELLO&&len==1&&*v==1)reply(op,0,id,caps,sizeof caps);
    else if((op==XU_REPLY||op==XU_STALL)&&waiting&&a==waiting){
        waiting=0;
        if(op==XU_STALL||len>XU_PACKET)IN(0,0)=1<<21;
        else{
            if(changing)alternate=changing-1;
            tx(0,v,len);
        }
        changing=0;
    }
    else if(op==XU_CONNECT){
        const uint8_t *profile=len==18+sizeof sim_config?sim_config:len==18+sizeof sim_iso?sim_iso:sim_vendor_config;
        if(len!=18u+profile[2])return;
        const uint8_t *device=profile==sim_vendor_config?sim_vendor:sim_device;
        for(unsigned i=0;i<18;i++)if(v[i]!=device[i])return;
        for(unsigned i=0;i<len-18;i++)if(v[18+i]!=profile[i])return;
        cfg=profile;alternate=0;
        pending[0]=id;D(0x804)=0;
    }else if(op==XU_TRANSFER&&configured&&(a==129||a==130)){
        if(a==130&&(len!=3||v[0]||v[1]!=3||v[2]!=254))return;
        pending[a&15]=id;tx(a&15,v,len);
    }else if(op==XU_TRANSFER&&configured&&a==1&&len==1){read_id=id;arm(1);}
    else if(op==XU_DISCONNECT){configured=alternate=waiting=0;D(0x804)=2;reply(op,0,id,0,0);}
    else if(op==XU_HALT&&len==2)reply(op,0,id,v,len);
    else if(op==XU_CANCEL&&a==1){OUT(1,0)=1u<<30;reply(op,a,id,0,0);}
}
static void rx(void){
    unsigned s=D(0x20),ep=s&15,len=(s>>4)&2047;
    uint8_t buf[64];
    if(len>64)return;
    for(unsigned i=0;i<len;i+=4){
        unsigned w=FIFO(0);
        for(unsigned j=0;j<4;j++)buf[i+j]=w>>(8*j);
    }
    if(!ep){
        if((s>>17&15)==6&&len==8)setup(buf);
        else if(remaining&&(s>>17&15)==2){
            if(len==remaining){
                for(unsigned i=0;i<len;i++)control[8+i]=buf[i];
                forward_setup();
            }else IN(0,0)=1<<21;
            remaining=0;
        }
        arm(0);
    }else if(FRONT){
        if(used+len<=sizeof usb)for(unsigned i=0;i<len;i++)usb[used++]=buf[i];
        if(used>=4&&used>=4u+usb[3]){
            if(xu_valid(usb,used))send_link(usb,used);
            used=0;
        }
        arm(1);
    }else if(ep==1){
        unsigned f=D(0x808)>>8;
        uint8_t msg[66];msg[0]=f;msg[1]=f>>8;
        for(unsigned i=0;i<len;i++)msg[2+i]=buf[i];
        reply(XU_TRANSFER,1,read_id,msg,len+2);
    }
}
void run(void){
    D(0x800)=3;arm(0);D(0x804)=FRONT?0:2;
    // The simulation advances one FIFO event at a time. No timed sleeps.
    for(;;){
        if(D(0x14)&(1<<12)){D(0x14)=1<<12;configured=alternate=waiting=remaining=0;used=zlp=0;arm(0);}
        if(D(0x14)&16)rx();
        // The upstream reader posts 128 bytes. End an exact 64-byte
        // frame with a zero-length packet before sending another reply.
        if(FRONT&&zlp&&(IN(1,8)&1)){zlp=0;tx(1,0,0);}
        if((UART(0x1c)&0x3ff)&&(!FRONT||!(IN(1,0)&(1u<<31)))){
            serial[su++]=UART(0);
            if(su>=4&&(su==4u+serial[3]||su==sizeof serial)){
                on_frame(serial,su);su=0;
            }
        }
        if(!FRONT)for(unsigned i=1;i<=2;i++)if(pending[i]&&(IN(i,8)&1)){
            unsigned f=D(0x808)>>8;
            reply(XU_TRANSFER,128+i,pending[i],(uint8_t[]){f,f>>8},2);
            pending[i]=0;IN(i,8)=1;
        }
    }
}
