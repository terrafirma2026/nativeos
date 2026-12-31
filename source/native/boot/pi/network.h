// The GENET ring belongs to board.c. Run the protocol and SSH foreground
// only after the ring has returned its borrowed descriptors.
#include "network/host.h"
NetworkHost net_host;
static uint64_t ticks(void){return pi_ticks();}
static int tick_before(uint64_t a,uint64_t b){return (int64_t)(a-b)<0;}
#include "network/routes.h"

static unsigned disconnected,packet_ready,seed_words,attempts;
static uint32_t seed[8];
static uint64_t transport_due;
unsigned pi_address(void){return wired.addr;}
uint64_t lab_time(void){return pi_ms();}
uint8_t *lab_tx(void){
    uint8_t *p=tx_buffer();
    return p?p+14:NULL;
}
int lab_send(size_t n){
    return !disconnected&&route_send(tx_slot(),n);
}
static void clear_seed(void){
    for(unsigned i=0;i<8;i++)((volatile uint32_t *)seed)[i]=0;
    seed_words=attempts=0;
}
static void pi_link_lost(void){
    clear_seed();
    packet_ready=0;
    disconnected=1;
    transport_due=0;
}
static int pi_ip_input(const uint8_t *p,unsigned n){
    if(!net_host.api||disconnected)return 0;
    int bytes=route_input(p,n);
    if(!bytes)return 0;
    transport_receive(p+14,bytes);
    packet_ready=1;
    return 1;
}
// After an unplug wait for a parked file operation to return before
// retiring its peer. The desktop and SD controller keep making progress.
int pi_transport(int working,int completed){
    if(disconnected){
        if(working)return 0;
        disconnected=0;
        if(net_host.api){
            transport_close();
            lab_listen();
            pi_ssh_status(0);
            return 1;
        }
    }
    if(wired.phase!=NET_ONLINE)return 0;
    uint64_t now=pi_ticks();
    if(!packet_ready&&!completed&&transport_due&&now<transport_due)return 0;
    if(!net_host.api){
        // Never seed a network session with the DHCP fallback counter.
        while(seed_words<8&&rng_read(seed+seed_words))seed_words++;
        if(seed_words<8){
            if(hw.rng&&++attempts<10)transport_due=now+hz/10;
            else{
                clear_seed();
                transport_due=UINT64_MAX;
                pi_log("Transport unavailable until next lease (RNG200)\n");
            }
            return 0;
        }
        route_start();
        transport_open(wired.addr,(uint8_t *)seed,hw.console?hw.keys:NULL);
        clear_seed();
        pi_log("IPv4 transport ready\n");
    }
    packet_ready=0;
    uint64_t delay=transport_turn();
    transport_due=pi_ticks()+delay*hz/1000000;
    return 0;
}
