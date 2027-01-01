// Checked RV64IM interpreter. The x86-64 backend only emits an NX64 file here.
// Registers hold offsets, never host pointers. Every guest memory access uses
// the same extent. The only guest messages are short text and run status.
#ifndef NATIVE_RV_H
#define NATIVE_RV_H
#include "../cc.h"
#include "../../apps/x64/image.h"
#include "tiny.h"
enum { RV_RAM=4<<20,RV_SOURCE=RV_RAM-16384,RV_STEPS=16000000,RV_CODE=4096 };
_Static_assert(TINY_RV_BYTES<0xc0000-RV_CODE&&TINY_X64_BYTES<0xc0000-RV_CODE,
               "TinyCC exceeds heap boundary");
#ifndef NATIVE_STORE_COMPILER_H
#if !__STDC_HOSTED__
#error "Freestanding builds must load TinyCC through Store"
#endif
// Standalone compiler and desktop fixtures have no mounted workspace.
#include "unpack.h"
static const char *tiny_load(unsigned char *dst,int cross){
    static unsigned char pair[TINY_PACKAGE_BYTES];
    if(!tiny_unpack(pair,sizeof pair,tiny_seed,sizeof tiny_seed))return "Invalid TinyCC package";
    __builtin_memcpy(dst,pair+(cross?TINY_RV_BYTES:0),cross?TINY_X64_BYTES:TINY_RV_BYTES);
    return NULL;
}
#endif
static uint64_t rv_sign(uint64_t x,unsigned n){
    uint64_t bit=UINT64_C(1)<<(n-1);
    return ((x&(bit*2-1))^bit)-bit;
}
static uint64_t rv_div(uint64_t a,uint64_t b,unsigned op){
    if(!b)return op&2?a:UINT64_MAX;
    if(op&1)return op&2?a%b:a/b;
    if(a==(UINT64_C(1)<<63)&&b==UINT64_MAX)return op&2?0:a;
    return op&2?(int64_t)a%(int64_t)b:(int64_t)a/(int64_t)b;
}
static int rv_text(char *out,const unsigned char *mem,uint64_t ptr){
    unsigned n=0;
    if(ptr<RV_CODE||ptr>=RV_RAM)return 0;
    while(n<NC_OUTPUT-1&&ptr<RV_RAM&&mem[ptr]){
        unsigned c=mem[ptr++];
        out[n++]=c>=32&&c<=126?(char)c:' ';
    }
    out[n]=0;
    return n!=0;
}
static void rv_execute(unsigned char *m,NativeCResult *result,void (*turn)(void)){
    uint64_t r[32]={[2]=RV_SOURCE,[10]=RV_SOURCE},pc=RV_CODE;
    for(unsigned i=1;i<=RV_STEPS;i++){
        if(turn&&!(i&4095))turn();
        result->steps=i;
        if(!pc){result->value=(int32_t)r[10];return;}
        if(pc<RV_CODE||pc>RV_RAM-4||(pc&3))goto fault;
        uint32_t inst;
        __builtin_memcpy(&inst,m+pc,4);
        unsigned op=inst&127,rd=inst>>7&31,f=inst>>12&7,ext=inst>>25;
        uint64_t a=r[inst>>15&31],b=r[inst>>20&31],imm=rv_sign(inst>>20,12);
        uint64_t next=pc+4,v=0;
        switch(op){
        case 0x37:v=rv_sign(inst&~4095u,32);break;
        case 0x17:v=pc+rv_sign(inst&~4095u,32);break;
        case 0x6f:
            v=next;
            next=pc+rv_sign(((inst>>31)<<20)|(inst&0xff000)|((inst>>20&1)<<11)|
                            ((inst>>21&1023)<<1),21);
            break;
        case 0x67:v=next;next=(a+imm)&~UINT64_C(1);break;
        case 0x63:{
            unsigned take;
            if(f<=1)take=a==b;
            else if(f>=6)take=a<b;
            else if(f>=4)take=(int64_t)a<(int64_t)b;
            else goto invalid;
            if(take!=(f&1))next=pc+rv_sign(((inst>>31)<<12)|((rd&1)<<11)|
                                          ((ext&63)<<5)|(rd&30),13);
            rd=0;break;
        }
        case 3:case 0x23:{
            unsigned n=1u<<(f&3);
            uint64_t addr=a+(op==3?imm:rv_sign((ext<<5)|rd,12));
            if(addr<RV_CODE||addr>RV_RAM-n)goto fault;
            if(op==3){
                for(unsigned k=0;k<n;k++)v|=(uint64_t)m[addr+k]<<(8*k);
                if(f<3)v=rv_sign(v,8*n);
            }else{
                for(unsigned k=0;k<n;k++)m[addr+k]=(unsigned char)(b>>(8*k));
                rd=0;
            }
            break;
        }
        case 0x13:case 0x1b:case 0x33:case 0x3b:{
            int word=op&8,reg=op&32;
            if(!reg)b=imm;
            unsigned shift=b&(word?31:63);
            if(reg&&ext==1){
                if(word){
                    a=f&1?(uint32_t)a:rv_sign(a,32);
                    b=f&1?(uint32_t)b:rv_sign(b,32);
                }
                if(!f)v=a*b;
                else if(f<4){
                    v=(uint64_t)(((unsigned __int128)a*b)>>64);
                    if(f<=2&&(int64_t)a<0)v-=b;
                    if(f==1&&(int64_t)b<0)v-=a;
                }else v=rv_div(a,b,f);
            }else switch(f){
                case 0:v=reg&&ext==32?a-b:a+b;break;
                case 1:v=a<<shift;break;
                case 2:v=(int64_t)a<(int64_t)b;break;
                case 3:v=a<b;break;
                case 4:v=a^b;break;
                case 5:
                    if(word)a=ext&32?rv_sign(a,32):(uint32_t)a;
                    v=ext&32?(uint64_t)((int64_t)a>>shift):a>>shift;break;
                case 6:v=a|b;break;
                case 7:v=a&b;break;
            }
            if(word)v=rv_sign(v,32);
            break;
        }
        case 15:rd=0;break; // Ordinary memory fences have no work in this single guest.
        case 0x73:
            if(inst!=0x73||r[17]>2)goto invalid;
            if(!r[17]){
                result->error=rv_text(result->output,m,r[10])?result->output:"Compiler error";
                return;
            }
            if(r[17]==1&&!rv_text(result->output,m,r[10]))result->output[0]=0;
            rd=0;break;
        default:goto invalid;
        }
        if(rd)r[rd]=v;
        pc=next;
    }
    result->error="Guest instruction limit reached";return;
fault:
    result->error="Guest memory fault";return;
invalid:
    result->error="Unsupported guest instruction";
}
static void tiny_guest(const char *s,unsigned n,NativeCResult *result,
                       unsigned char *mem,void (*turn)(void),int cross){
    *result=(NativeCResult){0};
    if(!mem){result->error="No free memory for TinyCC";return;}
    if(!s||!n||n>8192){result->error="Use up to 8 KiB of C source";return;}
    result->error=tiny_load(mem+RV_CODE,cross);
    if(result->error)return;
    // The guest starts at RV_CODE. tiny_load filled its image, so clear
    // only the remaining addressable memory, including the source trailer.
    unsigned pos=RV_CODE+(cross?TINY_X64_BYTES:TINY_RV_BYTES);
    while(pos<RV_RAM){
        unsigned block=RV_RAM-pos<65536?RV_RAM-pos:65536;
        __builtin_memset(mem+pos,0,block);
        pos+=block;
        if(turn)turn();
    }
    for(unsigned i=0;i<n;i++){
        if(!s[i]){result->error="Invalid source";return;}
        mem[RV_SOURCE+i]=(unsigned char)s[i];
    }
    rv_execute(mem,result,turn);
}
static inline void tiny_run(const char *s,unsigned n,NativeCResult *result,
                     unsigned char *mem,void (*turn)(void)){
    tiny_guest(s,n,result,mem,turn,0);
}
// Borrow the NX64 header and payload until the next compiler run. No guest
// pointers escape. Treat every output byte as untrusted, including metadata.
typedef struct {unsigned char *file;unsigned length,entry;} TinyImage;
static inline TinyImage tiny_x64(const char *s,unsigned n,NativeCResult *result,
                                unsigned char *mem,void (*turn)(void)){
    tiny_guest(s,n,result,mem,turn,1);
    if(result->error)return (TinyImage){0};
    unsigned off=(unsigned)result->value;
    result->value=0;
    if(off>=RV_CODE&&off<=RV_RAM-12){
        unsigned char *file=mem+off+4;
        uint32_t size;unsigned entry;
        __builtin_memcpy(&size,mem+off,4);
        if(size<=RV_RAM-off-12&&nx64_image(file,size+NX64_HEADER,&entry))
            return (TinyImage){file,size+NX64_HEADER,entry};
    }
    result->error="Invalid x86-64 compiler output";
    return (TinyImage){0};
}
#endif
