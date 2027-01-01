// Arm DEN0098. RND32 returns the least significant 32 bits in w3.
// A denied or empty request must never become a transport seed.
static void rng_start(void){
    int version=arm_smccc(0x84000050,0,0,NULL);
    hw.rng=version>=0x10000&&arm_smccc(0x84000051,0x84000053,0,NULL)==0;
}
static int rng_read(uint32_t *out){
    return hw.rng&&!arm_smccc(0x84000053,32,0,out);
}
#include "entropy.h"
