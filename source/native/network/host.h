#pragma once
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
    unsigned udp,listeners;
    unsigned long long rx,tx;
} NetworkHost;
extern NetworkHost net_host;
int lab_neighbor(unsigned ip,unsigned *hop);
