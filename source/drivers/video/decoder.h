#pragma once
#include "../../sdk/inference.h"
// A decoder retains its surface until the next submission or close.
// A successful submission signals the foreground once after DMA retires.
// Query result there. Receive into borrowed input only while idle.
// Report each accepted fragment once. Completion releases the input.
typedef struct {
    unsigned max_bytes;
    uint8_t *(*input)(void);
    void (*fragment)(const uint8_t *,unsigned start,unsigned end);
    int (*describe)(NativeImage *);
    int (*submit)(const uint8_t *,unsigned,const NativeImage *,void (*signal)(void));
    const uint8_t *(*result)(void);
} FrameDecoder;
static const FrameDecoder *active_decoder;
