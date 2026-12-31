// Pi 4 foreground only. Never call a driver or yield with vector state live.
#include <arm_neon.h>
#include "pixels.h"
#ifndef COUNT_PIXELS
#define COUNT_PIXELS(n) ((void)0)
#endif
#define ISA neon
#define LANES 4
#define ATTR
#include "vector.inc"
const PixelOps neon_pixels={fill_neon,blend_neon,blit_neon,store_neon,store_neon};
