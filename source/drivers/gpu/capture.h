#pragma once
// A completed top-down BGR24 frame belongs to the foreground consumer
// until its callback returns. Never retain the pointer or block the driver.
typedef struct {
    void (*frame)(void *context,const uint8_t *pixels,unsigned width,unsigned height,unsigned sequence);
    void *context;
} VideoSink;
