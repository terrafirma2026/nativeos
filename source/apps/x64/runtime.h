// NX64 programs run as trusted ring-0 code. There is no user-mode transition, time slice or fault recovery: a
// bad program can stop or corrupt the machine, like any other kernel code.
#include "ring0.h"
#include "local.h"
static int native_x64_run(const unsigned char *code,unsigned size,unsigned entry,int *result){
    nx_reason="Invalid NX64 image.";
    nx_output[0]=0;
    if(!code||!size||size>NX_MAX||entry>=size||!result||nx_busy)return 0;
    NxSpace s={0};
    if(!nx_allocate(&s,code,size,entry,0)){
        nx_reason="No NX64 address space.";return 0;
    }
    int value=nx_call(&s,entry);
    *result=value;
    if(!value&&nx_mail(&s)->magic==NX_MAIL_WINDOW){
        if(nx_local_open(&s,entry))return NX64_OPENED;
        nx_reason="Invalid x86-64 window reply.";
        nx_release(&s);return 0;
    }
    const uint8_t *text=s.data+NX_MAX-sizeof nx_output;
    unsigned n=0;
    while(n<sizeof nx_output-1&&text[n]>=32&&text[n]<127){
        nx_output[n]=(char)text[n];n++;
    }
    nx_output[n]=0;
    nx_release(&s);
    return 1;
}
