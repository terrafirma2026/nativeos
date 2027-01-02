// One spelling and report ID across the local Console and SSH. Local
// commands are opt-in. SSH still checks the authenticated role separately.
#pragma once
#include <stdint.h>
#include <stddef.h>
unsigned lab_board_command(const char *s,size_t n,int local){
    static const struct {uint8_t code,local;char name[17];} reports[]={
        {1,1,"pci"},
        {2,0,"pci bars"},
        {3,1,"mem"},
        {4,0,"mem test"},
        {5,1,"rtc"},
        {6,1,"board"},
        {7,1,"sensors"},
        {8,1,"watchdog"},
        {9,1,"sata"},
        {10,1,"usb"},
        {11,0,"usb start"},
        {12,1,"bluetooth"},
        {13,1,"bluetooth scan"},
        {14,1,"bluetooth stop"},
        {15,0,"desktop bt"},
        {30,0,"desktop"},
        {31,0,"desktop files"},
        {32,0,"desktop console"},
        {33,0,"desktop monitor"},
        {34,0,"desktop settings"},
        {35,0,"desktop show"},
        {36,0,"mem latency"},
        {37,0,"mem copy"},
        {38,0,"simd"},
        {39,0,"desktop about"},
        {40,0,"desktop computer"},
        {41,0,"desktop notepad"},
        {42,0,"desktop devices"},
        {43,1,"audio"},
        {44,1,"wifi"},
        {45,1,"wifi verify"},
        {46,1,"wifi init"},
        {47,1,"audio test"},
        {48,0,"desktop sound"},
        {49,1,"audio pins"},
        {50,1,"wifi scan"},
        {51,0,"desktop wifi"},
        {52,0,"io test"},
        {53,1,"gpu"},
        {54,0,"desktop display"},
        {55,1,"dma"},
        {68,0,"driver check"},
        {69,0,"nvme"},
        {70,0,"fs"},
#if defined(NATIVE_X64_HOST) && !defined(NATIVE_PORTABLE)
        {71,0,"desktop bench"},
        {72,0,"cycles"},
#ifdef NATIVE_INT8
        {83,0,"int8"},{84,0,"int8 1"},{85,0,"int8 2"},{86,0,"int8 3"},
        {87,0,"int8 12"},{88,0,"int8 123"},{89,0,"int8 soak"},{90,0,"int8 post"},
        {91,0,"int8 log 1"},{92,0,"int8 log 2"},{93,0,"int8 log 3"},
        {94,0,"int8 compare"},{95,0,"int8 compare 1"},
        {96,0,"int8 s8 soak"},{97,0,"int8 u8 soak"},
        {98,0,"infer"},{99,0,"infer scalar"},{100,0,"infer result"},
        {101,0,"infer trace"},
        {102,0,"infer conv"},{103,0,"infer conv c"},
        {104,0,"infer depth"},{105,0,"infer depth c"},
        {106,0,"infer max"},{107,0,"infer max c"},
        {108,0,"infer avg"},{109,0,"infer avg c"},
#endif
#ifdef NATIVE_TRACE
        {79,0,"trace start"},
        {80,0,"trace cycles"},
        {81,0,"trace stop"},
        {82,0,"trace"},
#endif
#endif
    };
    static const char dma[][13]={"dma reads ","dma desktop ","dma remote "};
    if(!n||n>=sizeof reports[0].name)return 0;
    for(size_t k=0;k<n;k++)if(!s[k])return 0;
#ifdef BOARD_MALI
    if(local&&n==9&&!__builtin_memcmp(s,"gpu check",9))return 73;
    if(local&&n==7&&!__builtin_memcmp(s,"gpu csf",7))return 74;
    if(local&&n==9&&!__builtin_memcmp(s,"gpu queue",9))return 75;
    if(local&&n==8&&!__builtin_memcmp(s,"gpu blit",8))return 76;
    if(local&&n==6&&!__builtin_memcmp(s,"gpu on",6))return 77;
    if(local&&n==7&&!__builtin_memcmp(s,"gpu off",7))return 78;
#endif
    for(unsigned i=0;i<sizeof reports/sizeof *reports;i++){
        const char *name=reports[i].name;
        if((!local||reports[i].local)&&!name[n]&&!__builtin_memcmp(s,name,n))
            return reports[i].code;
    }
    if(s[n-1]>='0'&&s[n-1]<='3'&&n<=sizeof dma[0])
        for(unsigned i=0;i<sizeof dma/sizeof *dma;i++)
            if(!dma[i][n-1]&&!__builtin_memcmp(s,dma[i],n-1))return 56+4*i+s[n-1]-'0';
    return 0;
}
