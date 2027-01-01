#pragma once
#include "../../../../core/dma.h"
enum { QUZ_PCI=0xa0f08086u, QUZ_BYTES=1322980 };
enum { Q_RX,Q_TX,Q_CMD,Q_FW,Q_COUNT };
extern EngineChannel quz_channels[Q_COUNT];
static inline void quz_cancel_channels(void){
    for(unsigned i=0;i<Q_COUNT;i++){
        EngineChannel *c=quz_channels+i;
        channel_cancel(c,channel_ticket(c));
    }
}
static inline void quz_idle_channels(void){
    for(unsigned i=0;i<Q_COUNT;i++)channel_quiesce(quz_channels+i);
}
