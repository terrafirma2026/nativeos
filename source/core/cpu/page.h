// Byte offsets in each worker's private SIPI page. Included by C and gas.
#ifndef NATIVE_AP_PAGE_H
#define NATIVE_AP_PAGE_H
#define AP_ENTRY32       0x040
#define AP_GDTR          0x1b0
#define AP_FAR32         0x1b8
#define AP_GDT           0x1c0
#define AP_EXPECTED_ID   0x200
#define AP_SPEED_MODE    0x204
#define JOB_CLOCK        0x208
#define AP_BSP_ID        0x210
#define AP_TIMER_MODE    0x218
#define AP_LAPIC_HZ      0x21c
#define AP_X2APIC        0x224
#define AP_PML4          0x230
#define AP_NX            0x234
#define AP_FAR64         0x238
#define AP_PAT           0x240
#define AP_STACK         0x248
#define AP_REQUEST       0x250
#define AP_ROOT          0x258
#define AP_ENTER         0x260
#define AP_STEP          0x268
#define AP_QUEUE_PTR     0x270
#define AP_POLICY        0x278

// MONITOR must cover all requests. The final wake check reads the two
// adjacent 32-bit IRQ counters together, including on the HLT path.
#define AP_SPEED         0x280
#define JOB_REQUEST      0x284
#define AP_TIMER_COUNT   0x288
#define AP_QUEUE_IRQ     0x28c
#define AP_QUEUE_REQ     0x290
#define AP_MONITOR_BYTES 32
#define JOB_SIMD         0x2c0
#define AP_ACK           0x300
#define AP_RATIO         0x304
#define AP_ID            0x308
#define AP_HINT          0x30c
#define AP_QUEUE_ACK     0x310
#define AP_QUEUE_DONE    0x314
#define AP_QUEUE_SEEN    0x318
#define AP_INTX_HEAD     0x320
#define AP_INTX_FN       0x328
#define AP_TIMER_FN      0x330
#define JOB_REPLY        0x340
#define JOB_ACK          (JOB_REPLY+4)
#define JOB_PRIVATE      0x380

#define AP_ENTRY64       0x440
#define AP_CLOCK_STUB    0x580
#define AP_EOI_STUB      0x598
#define AP_SPURIOUS_STUB 0x5d0
#define AP_QUEUE_STUB    0x5e0
#define AP_INTX_STUB     0x640
#define AP_CODE_LIMIT    0xb00
#ifndef __ASSEMBLER__
#include <stdint.h>
static inline int worker_identified(volatile uint32_t *p){
    return p[AP_ACK/4]&&p[AP_ID/4]==p[AP_EXPECTED_ID/4];
}
#endif
#endif
