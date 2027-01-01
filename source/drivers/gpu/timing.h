#ifndef NATIVE_GPU_TIMING_H
#define NATIVE_GPU_TIMING_H
#include <stdint.h>
// Absolute pixel/line coordinates, clock in kHz. Flags 0 and 1 denote
// positive horizontal and vertical polarity respectively. Progressive only.
// GOP accepts up to 16,384 pixels. EDID and display engine coordinates
// top out at 8,192. Keep the clock wide for modes above 65,535 kHz.
typedef struct {
    uint16_t width,height;
    uint32_t clock_khz;
    uint16_t htotal,hsync_start,hsync_end,vtotal,vsync_start,vsync_end;
    uint32_t flags;
} GpuTiming;
_Static_assert(sizeof(GpuTiming)==24,"exact timing comparison requires no padding");
typedef struct {unsigned count;GpuTiming mode[48];unsigned pcm48;} GpuTimings;
static inline unsigned timing_millihz(const GpuTiming *t){
    uint64_t total=(uint64_t)t->htotal*t->vtotal;
    if(!total)return 0;
    uint64_t rate=((uint64_t)t->clock_khz*1000000+total/2)/total;
    return rate>UINT32_MAX?0:(unsigned)rate;
}
#endif
