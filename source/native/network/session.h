static int boot_loading=1;
#include "network/wired.h"
#include "core/cpu/seed.h"
void lab_display(UINT32 event){
    if(event<2)panel.ssh=event+1;
    if(event==2||event==3)panel.identify=event==2;
    paint_charts=1;
}
void lab_fault(void) __attribute__((noreturn));
void lab_fault(void){stop("Network stopped. Restart the machine.");}

#include "network/return_path.h"
#include "network/web_route.h"
#include "app_route.h"
void lab_web_finish(unsigned failure);
static int engine_dispatch(void);
void lab_wait(uint64_t tcp_us);
// Only the current executor frame can register a transport callback.
// Return the next TCP service delay in microseconds. Zero means runnable.
typedef UINT64 (*TransportStep)(void *);
static UINT64 transport_due,transport_irq;
static TransportStep transport_step;
static void *transport_arg;
void lab_transport(TransportStep fn,void *arg){
    transport_step=fn;transport_arg=arg;transport_due=0;
}
int lab_read(const UINT8 **dst){
    UINT8 *packet;
    int n=wired_receive(&packet,dst!=NULL);
    if(n<=0)return n;
    if(dst){
        int len=tcp_input(packet,n);
        if(!len&&web_state==WEB_ACTIVE)len=web_input(packet,n);
        if(!len)len=app_input(packet,n);
        if(len){*dst=packet+14;return len;}
    }
    return wired_reply(packet,n);
}
void lab_release(void){release_rx();}
UINT8 *lab_tx(void){
    UINT8 *buf=tx_buffer();
    // Egress can fill the ring after the RX admission check. Arm TX on
    // that first failed reservation and retry only if credit already returned.
    if(!buf&&!tx_blocked&&tx_credit())buf=tx_buffer();
    if(buf&&tx_blocked)tx_resume();
    return buf?buf+14:NULL;
}
int lab_send(UINTN n){
    UINT8 *p=ring->out[wr];
    if(n<28)return 0;
    // An app may query the same resolver as the Store. Only the Store's
    // own DNS packet may register its ephemeral return port.
    if(p[23]==6&&be16(p+34)==2222)return tcp_output(p,n)&&send(n+14);
    if(web_state==WEB_ACTIVE&&!(p[23]==17&&net_host.udp&&net_host.bound(17,be16(p+34)))&&
       web_output(p,n))return send(n+14);
    return app_output(p,n)&&send(n+14);
}
#include "session_stack.h"
// The provisioned stack stays allocated while the SSH listener is paused.
static int transport_tried;
static int ssh_available(void){
    return (net_host.paused||(web_online&&panel.ssh==1))&&provisioned&&
           !boot_loading&&!power_active&&!remote_job.run&&
           !established[0].port&&!established[1].port&&panel.ssh!=2&&
           web_state==WEB_IDLE&&!session_ended&&panel.phase==NET_ONLINE;
}
static void ssh_toggle(void){
    if(!ssh_available())return;
    net_host.paused=!net_host.paused;
    if(net_host.paused){panel.ssh=0;paint_charts=1;}
    if(!web_online)transport_tried=0;
}
static void online_transport(void){
    UINT64 seed[4]={0};
    transport_tried=1;
    if(new_seed(seed)){
        __builtin_memset(neighbors,0,sizeof neighbors);
        net_host.mask=wired.route.mask;
        web_online=1;
        network_session(wired.addr,provisioned?console_keys:NULL,seed);
        web_online=0;
        if(web_state==WEB_PENDING||web_state==WEB_ACTIVE)lab_web_finish(3);
        for(int i=0;i<4;i++)((volatile UINT64 *)seed)[i]=0;
    }
    if(tx_blocked)tx_resume();
    if(!session_ended){panel.ssh=-1;paint_charts=1;}
}
static void online_end(void){
    timer_cancel(&command_wake);
    lab_listen();
    extern void ws_remote_end(void);
    ws_remote_end();
    quiet_until=phy_due=0;
    panel.ssh=panel.identify=0;
    paint_charts=1;
    transport_tried=0;
    lease_due=0;
}

static void online_service(void){
    // Before boot finishes, or without TCP, still answer ARP and ping.
    if(!boot_loading&&!power_active&&!transport_tried)online_transport();
    else lab_read(NULL);
}
