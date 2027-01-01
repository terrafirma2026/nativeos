#ifndef NATIVE_IDENTITY_H
#define NATIVE_IDENTITY_H
#include <stdint.h>
// Capture the final map once, after the display and RAM mappings settle.
static uint64_t identity_root;
static uint64_t identity_active(void){
    uint64_t cr3,cr4;
    __asm__ volatile("mov %%cr3,%0;mov %%cr4,%1":"=r"(cr3),"=r"(cr4));
    return (cr4&(1ULL<<12))?0:cr3&UINT64_C(0x000ffffffffff000);
}
// Check every leaf used for code without changing firmware permissions.
static int identity_code(uint64_t root,uint64_t a,uint64_t bytes){
    if(!bytes||a>=(1ULL<<47)||bytes>(1ULL<<47)-a)return 0;
    uint64_t end=a+bytes;
    while(a<end){
        uint64_t table=root;
        for(int shift=39;shift>=12;shift-=9){
            if(!table||table>=(1ULL<<47))return 0;
            uint64_t e=((const uint64_t *)(uintptr_t)table)[(a>>shift)&511];
            if((e&3)!=3||(e>>63))return 0;
            table=e&UINT64_C(0x000ffffffffff000);
            if(shift==12||(e&128)){
                if(shift==39||((a^table)>>shift))return 0;
                a=((a>>shift)+1)<<shift;
                break;
            }
        }
    }
    return 1;
}
#endif
