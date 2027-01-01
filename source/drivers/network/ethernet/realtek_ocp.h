#pragma once
// Realtek MAC and GPHY OCP windows use even byte addresses. A read
// completes with bit 31 set. A write completes with the same bit clear.
enum { RTL_MAC_OCP=0xb0, RTL_PHY_OCP=0xb8, RTL_MII=0xa400 };
#define RTL_OCP_FLAG 0x80000000u
static inline UINT32 rtl_ocp(unsigned address,int write,UINT16 value){
    return (address<<15)|(write?RTL_OCP_FLAG|value:0);
}
