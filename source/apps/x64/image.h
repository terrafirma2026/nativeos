// NX64 files contain a tagged entry offset relative to the NXR1 payload.
#ifndef NATIVE_NX64_IMAGE_H
#define NATIVE_NX64_IMAGE_H
#include <stdint.h>
enum { NX64_HEADER=8, NX_MAX=65536, NX64_CAP=NX64_HEADER+NX_MAX };
// NW1 windows and NRD1 drivers share the same data layout.
enum { NX_MAIL_OFFSET=NX_MAX-512, NX_OUTPUT_SIZE=48, NX_MAIL_SIZE=NX_MAX-NX_MAIL_OFFSET-NX_OUTPUT_SIZE };
enum { NX64_RETURNED=1, NX64_OPENED=2 };
static inline int nx_printable(const char *p,unsigned cap){
    for(unsigned i=0;i<cap;i++){
        if(!p[i])return 1;
        if(p[i]<32||p[i]>126)return 0;
    }
    return 0;
}
// NXR1 is an NX64 payload with contiguous 64 KiB text and data regions.
// The file carries initialized bytes only. Pointer fixups follow the data.
static inline unsigned nx_u16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static inline int nx_layout(const uint8_t *p,unsigned n,unsigned entry){
    if(n<8||n>NX_MAX||p[0]!='N'||p[1]!='X'||p[2]!='R'||p[3]!='1')return 0;
    unsigned text=nx_u16(p+4)+1,data=nx_u16(p+6),end=text+data;
    return entry>=8&&entry<text&&data<=NX_MAIL_OFFSET&&end<=n&&!((n-end)&1);
}
static inline int nx_unpack(uint8_t *base,const uint8_t *p,unsigned n,unsigned entry){
    if(!nx_layout(p,n,entry))return 0;
    unsigned text=nx_u16(p+4)+1,data=nx_u16(p+6),end=text+data;
    __builtin_memcpy(base,p,text);
    __builtin_memset(base+text,0,NX_MAX-text);
    __builtin_memcpy(base+NX_MAX,p+text,data);
    __builtin_memset(base+NX_MAX+data,0,NX_MAX-data);
    for(unsigned i=end;i<n;i+=2){
        unsigned off=nx_u16(p+i);
        if(off<8||off+8>(off<text?text:end))return 0;
        uint64_t v;
        __builtin_memcpy(&v,p+off,8);
        v+=(uintptr_t)base;
        __builtin_memcpy(base+off+(off<text?0:NX_MAX-text),&v,8);
    }
    return 1;
}
static inline int nx_image(const uint8_t *file,unsigned length,unsigned *entry,unsigned a,unsigned b){
    if(!file||length<=NX64_HEADER||length>NX64_CAP||
       file[0]!='N'||file[1]!='X'||file[2]!=a||file[3]!=b)return 0;
    uint32_t offset;
    __builtin_memcpy(&offset,file+4,4);
    if(!(offset>>31))return 0;
    offset&=0x7fffffff;
    if(!nx_layout(file+NX64_HEADER,length-NX64_HEADER,offset))return 0;
    *entry=offset;
    return 1;
}
static inline int nx64_image(const uint8_t *file,unsigned length,unsigned *entry){
    return nx_image(file,length,entry,'6','4');
}
#endif
