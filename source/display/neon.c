// Pi 4 foreground only. Never call a driver or yield with vector state live.
#include <arm_neon.h>
#include "pixels.h"
#define ISA neon
#define LANES 4
#define ATTR
#include "vector.inc"
static void store_neon(uint32_t *d,const uint32_t *s,const uint32_t *old,unsigned n){
    for(unsigned i=0;i<n;i+=4){
        uint32x4_t v=vld1q_u32(s+i);
        if(!old){
            *(volatile Vec_neon *)(d+i)=v;
            COUNT_PIXELS(4);
        }else if(vmaxvq_u32(v^vld1q_u32(old+i))){
            store_tail(d+i,s+i,old+i,4);
        }
    }
}
const PixelOps neon_pixels={fill_neon,blend_neon,blit_neon,store_neon,store_neon};
