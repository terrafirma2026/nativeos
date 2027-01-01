#include <assert.h>
#include <stdio.h>
#include "core/cpu/page.h"
#include "core/cpu/int8_avx2.h"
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
}
