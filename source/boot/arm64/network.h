// A single transport and lease for the active wired link.
#include "network/host.h"
static uint64_t ticks(void){return arm_ticks();}
static int tick_before(uint64_t a,uint64_t b){return (int64_t)(a-b)<0;}
#include "network/routes.h"

static unsigned disconnected;
static uint64_t transport_due;
unsigned arm_address(void){return wired.addr;}
uint64_t lab_time(void){return arm_ms();}
uint8_t *lab_tx(void){
    uint8_t *p=tx_buffer();
    return p?p+14:NULL;
}
int lab_send(size_t n){
    return !disconnected&&route_send(tx_slot(),n);
}
static void arm_link_lost(void){
    entropy_clear();
    disconnected=1;
    transport_due=0;
}
static int arm_ip_input(const uint8_t *p,unsigned n){
    if(!net_host.api||disconnected)return 0;
    int bytes=route_input(p,n);
    if(!bytes)return 0;
    transport_receive(p+14,bytes);
    transport_due=0;
    return 1;
}
// After an unplug wait for a parked file operation to return before
// retiring its peer. The desktop and storage controller keep making progress.
int arm_transport(int working,int completed){
    if(disconnected){
        if(working)return 0;
        disconnected=0;
        if(net_host.api){
            transport_close();
            lab_listen();
            arm_ssh_status(0);
            return 1;
        }
    }
    if(wired.phase!=NET_ONLINE)return 0;
    uint64_t now=arm_ticks();
    if(!completed&&now<transport_due&&!entropy_batch.event)return 0;
    if(!net_host.api){
        transport_due=entropy_collect(now,hz);
        if(transport_due==UINT64_MAX)arm_log("Transport unavailable until next lease\n");
        if(transport_due)return 0;
        route_start();
        transport_open(wired.addr,(uint8_t *)entropy_seed.words,hw.console?hw.keys:NULL);
        entropy_clear();
        arm_log("IPv4 transport ready\n");
    }
    uint64_t delay=transport_turn();
    transport_due=arm_ticks()+delay*hz/1000000;
    return 0;
}

static uint64_t arm_net_deadline(uint64_t due){
    if(entropy_batch.event)return 0;
    if(net.due&&net.due<due)due=net.due;
    if(wired.phase==NET_ONLINE&&!disconnected&&transport_due<due)due=transport_due;
    return due;
}
