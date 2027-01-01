#include <assert.h>
#include <stdio.h>
#include "core/cpu/page.h"
#include "core/cpu/int8_unsigned.h"
static void unsigned_tests(void){
    // With independent activations the extrema are attained at the corners.
    for(int w=-128;w<=127;w++)for(int z=-128;z<=127;z++)
        for(int a=0;a<=255;a++){
            int p=a*w,q=a*z;
            int ok=p>=INT16_MIN&&p<=INT16_MAX&&q>=INT16_MIN&&q<=INT16_MAX&&
                   p+q>=INT16_MIN&&p+q<=INT16_MAX;
            assert(u8_safe(w,z,a)==ok);
        }
    assert(u8_safe(-128,-128,128)&&!u8_safe(-128,-128,129));
    assert(u8_safe(127,127,129)&&!u8_safe(127,127,130));
    assert(u8_safe(-128,127,255)&&!u8_safe(65,64,255));
    static I8Pair pair;
    unsigned seed=7;
    for(int t=0;t<6;t++){
        for(unsigned i=0;i<I8_M;i++)for(unsigned k=0;k<I8_K;k++){
            seed=1664525*seed+1013904223;
            unsigned a=t<2?255:t==2?0:t==3?(k&1?255:0):seed>>24;
            pair.a[i][k]=a;pair.s.a[i][k]=(int)a-128;
        }
        for(unsigned k=0;k<I8_K;k++)for(unsigned j=0;j<I8_N;j++){
            seed=1664525*seed+1013904223;
            pair.s.b[k][j]=t==0?64:t==1?-64:t==2?1:t==3?(k&1?-128:127):
                              t==4?(k&1?1:127):(int)(seed%129)-64;
        }
        assert(u8_weights(&pair.s));
        if(t<2)assert(u8_reg(pair.a[0],pair.s.b[0])==(t?-1:1)*255*64*U8_REG_MACS);
        u8_pack(&pair);
        for(unsigned rows=4;rows<=5;rows++)
            for(unsigned i=0;i<I8_M;i+=rows)assert(!u8_verify(&pair,i,rows));
    }
    pair.s.b[0][0]=-128;pair.s.b[1][0]=-1;
    assert(!u8_weights(&pair.s));
    pair.s.b[0][0]=127;pair.s.b[1][0]=2;
    assert(!u8_weights(&pair.s));
    puts("PASS all 16777216 pair bounds, U8 register extrema and both corrected GEMM tiles");
}
int main(void){
    if(!__builtin_cpu_supports("avx2")){puts("SKIP AVX2 unavailable");return 0;}
    static _Alignas(64) I8Matrix m;
    int8_t *p=(int8_t *)&m;
    unsigned seed=17;
    for(int t=0;t<4;t++){
        for(unsigned i=0;i<sizeof m.a+sizeof m.b;i++){
            seed=1664525*seed+1013904223;
            p[i]=t==0?-128:t==1?127:t==2?(i&1?-128:127):(int8_t)(seed>>24);
        }
        assert(i8_reg(p)==i8_ref(p,p+16,16,1)*(I8_REG_MACS/16));
        assert(i8_dot(p)==i8_ref(p,p+I8_BATCH,I8_BATCH,1));
        for(unsigned rows=4;rows<=6;rows+=2){
            i8_pack(&m);
            for(unsigned i=0;i<I8_M;i+=rows)assert(!i8_verify(&m,i,rows));
        }
    }
    puts("PASS signed INT8 register, stream and full GEMM, including both extrema");
    unsigned_tests();
}
