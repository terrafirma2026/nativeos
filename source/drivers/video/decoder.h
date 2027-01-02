#pragma once
#include "../../sdk/inference.h"
struct Report;
// A built-in driver offers baseline AVC on its already detected device.
// Probe is read-only. Only open may start asynchronous hardware ownership.
// A decoder retains its surface until the next submission or close.
// A successful submission signals the foreground once after DMA retires.
// Query result there. Receive into borrowed input only while idle.
// Report each accepted fragment once. Completion releases the input.
typedef struct {
    const char *name;
    int (*present)(void);
    int (*open)(void);
    int (*close)(void);
    void (*event)(void);
    void (*report)(struct Report *);
    unsigned (*readback)(uint8_t *); // Packed NV12 bytes, NULL queries size.
    unsigned max_bytes;
    uint8_t *(*input)(void);
    void (*fragment)(const uint8_t *,unsigned start,unsigned end);
    int (*describe)(NativeImage *);
    int (*submit)(const uint8_t *,unsigned,const NativeImage *,void (*signal)(void));
    const uint8_t *(*result)(void);
} FrameDecoder;
// One stream, one owner. Keep the owner through wake, faults and late DMA.
static const FrameDecoder *decoder_driver,*decoder_owner;
static uint64_t decoder_seen;
static inline int decoder_register(const FrameDecoder *d){
    if(decoder_driver||!d||!d->name||!d->present||!d->open||!d->close||
       !d->max_bytes||!d->input||!d->describe||!d->submit||!d->result||!d->present())return 0;
    decoder_driver=d;
    return 1;
}
static inline int decoder_open(void){
    if(!decoder_driver||decoder_owner||!decoder_driver->open())return 0;
    decoder_owner=decoder_driver;
    return 1;
}
static inline int decoder_close(void){
    if(decoder_owner&&!decoder_owner->close())return 0;
    decoder_owner=NULL;
    return 1;
}
static inline void decoder_irq(uint64_t seq){
    if(seq==decoder_seen)return;
    decoder_seen=seq;
    if(decoder_owner&&decoder_owner->event)decoder_owner->event();
}
