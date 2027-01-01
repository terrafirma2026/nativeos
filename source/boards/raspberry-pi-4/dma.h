// BCM2711 cached buffers are 64-byte aligned and own complete cache lines.
// Prepare before handing memory to hardware, invalidate after a DMA write.
#pragma once
#include "core/dma.h"
enum PiDmaSync { PI_TX, PI_RX_PREPARE, PI_RX_COMPLETE };
static inline void pi_dma_sync(const volatile void *base,unsigned n,enum PiDmaSync op){
    uintptr_t p=(uintptr_t)base;
    for(unsigned i=0;i<n;i+=64){
        if(op==PI_TX)__asm__ volatile("dc cvac,%0"::"r"(p+i):"memory");
        else if(op==PI_RX_PREPARE)__asm__ volatile("dc civac,%0"::"r"(p+i):"memory");
        else __asm__ volatile("dc ivac,%0"::"r"(p+i):"memory");
    }
    __asm__ volatile("dsb sy":::"memory");
}
// Only the SoC USB controller uses this bus alias. PCIe uses direct addresses.
static inline int dwc_dma_range(const uint8_t *p,unsigned n){
    return (uintptr_t)p<0x40000000u&&n<=0x40000000u-(uintptr_t)p;
}
static inline uint32_t dwc_dma(uint8_t *p,unsigned n,int receive){
    if(arm_dma_window(p,n))dma_release();
    else pi_dma_sync(p,n,receive?PI_RX_PREPARE:PI_TX);
    return (uint32_t)(uintptr_t)p|0xc0000000u;
}
static inline void dwc_dma_complete(uint8_t *p,unsigned n){
    if(arm_dma_window(p,n))dma_acquire();
    else pi_dma_sync(p,n,PI_RX_COMPLETE);
}
