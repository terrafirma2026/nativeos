#pragma once
#define NATIVE_NETWORK_HOST 1
#include <stdint.h>
#include "../dev/tiny/include/native.h"
#include "../dev/tiny/include/network.h"

// The foreground owns both sides. Transport callbacks only publish readiness.
typedef struct {
    const NativeNetwork *api;
    void (*release)(void);
    int (*bound)(unsigned protocol,unsigned port);
    void (*resolved)(unsigned hop);
    unsigned pending,subscribed,paused,mask;
    unsigned (*connections)(void);
    // Independent of window lifetime. A null callback closes the binding.
    int (*subscribe)(uint32_t peer,unsigned port,void (*rx)(const uint8_t *,unsigned));
    int (*reply)(const void *,unsigned);
    unsigned udp,listeners;
    unsigned long long rx,tx;
} NetworkHost;
extern NetworkHost net_host;
int lab_neighbor(unsigned ip,unsigned *hop);
void transport_open(uint32_t ip,const uint8_t *seed,const uint8_t *keys);
void transport_receive(const uint8_t *ip,unsigned n);
uint64_t transport_turn(void);
void transport_close(void);
