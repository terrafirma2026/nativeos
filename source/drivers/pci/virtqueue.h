// VirtIO 1.2 split queues. The selected queue size can be smaller.
#pragma once
enum { VQ_CAPACITY=256 };
typedef struct { UINT64 addr; UINT32 bytes; UINT16 flags,next; } VDesc;
typedef struct { UINT32 id,bytes; } VUsed;
typedef struct {
    VDesc desc[VQ_CAPACITY];
    UINT16 flags,avail,ids[VQ_CAPACITY];
    volatile UINT16 device_flags,used;
    volatile VUsed done[VQ_CAPACITY];
} VRing;
typedef struct {
    VRing *mem;
    volatile UINT16 *notify;
    UINT16 head,tail;
} VQueue;
typedef struct VCommon VCommon;
static void vq_notify(VQueue *q,unsigned index){
    fence();
    *q->notify=index;
}
