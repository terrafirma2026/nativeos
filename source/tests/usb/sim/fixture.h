// Private QEMU test identities only. A vendor loopback with a boot mouse.
#pragma once
#include <stdint.h>
static const uint8_t sim_report[]={
    5,1,9,2,161,1,9,1,161,0,5,9,25,1,41,3,21,0,37,1,149,3,117,1,129,2,
    149,1,117,5,129,1,5,1,9,48,9,49,21,129,37,127,117,8,149,2,129,6,192,192
};
static const uint8_t sim_device[]={18,1,0,2,0,0,0,64,0xfe,0xca,2,0xee,0,1,0,0,0,1};
static const uint8_t sim_config[]={
    9,2,57,0,2,1,0,128,50,
    9,4,0,0,2,255,0,0,0,7,5,1,2,64,0,0,7,5,129,2,64,0,0,
    9,4,1,0,1,3,1,2,0,9,33,17,1,0,1,34,sizeof sim_report,0,7,5,130,3,3,0,1
};
static const uint8_t sim_motion[]={0,3,254};
// One vendor function, with matching endpoints on both buses.
static const uint8_t sim_vendor[]={18,1,0,2,0,0,0,64,0xfe,0xca,3,0xee,0,1,0,0,0,1};
static const uint8_t sim_vendor_config[]={
    9,2,39,0,1,1,0,128,50,9,4,0,0,3,255,0,0,0,
    7,5,1,2,64,0,0,7,5,129,2,64,0,0,7,5,130,3,3,0,1
};
// Full-speed streaming alternate. Default setting consumes no bandwidth.
static const uint8_t sim_iso[]={
    9,2,41,0,1,1,0,128,50,9,4,0,0,0,255,0,0,0,
    9,4,0,1,2,255,0,0,0,7,5,1,1,64,0,1,7,5,129,1,64,0,1
};
