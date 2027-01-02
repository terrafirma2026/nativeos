#pragma once
#include "../../sdk/inference.h"
// A decoder retains its surface until the next submission or close.
// A successful submission signals the foreground once after DMA retires.
// Query result there. Compressed input may be reused after submission.
typedef struct {
    unsigned max_bytes;
    int (*describe)(NativeImage *);
    int (*submit)(const uint8_t *,unsigned,const NativeImage *,void (*signal)(void));
    const uint8_t *(*result)(void);
} FrameDecoder;
static const FrameDecoder *active_decoder;
