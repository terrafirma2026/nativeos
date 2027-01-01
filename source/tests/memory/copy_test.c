#include "core/memory/copy.h"
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
static unsigned char ref[8192],actual[8192],initial[8192];
static void check(unsigned from,unsigned to,unsigned n){
    memcpy(actual,initial,sizeof(actual));memcpy(ref,initial,sizeof(ref));
    memmove(ref+to,ref+from,n);
    assert(copy_move(actual+to,actual+from,n)==actual+to);
    assert(!memcmp(ref,actual,sizeof(ref)));
}
int main(void){
    for(unsigned i=0;i<sizeof(initial);i++)initial[i]=(i*131+(i>>6))&255;
    for(unsigned n=0;n<=192;n++)for(unsigned d=0;d<=80;d++){
        check(65,65+d,n);check(65+d,65,n);
    }
    for(unsigned n=1;n<=4096;n=n<256?n+1:n*2){
        unsigned char *a=malloc(n),*b=malloc(n);assert(a&&b);
        memcpy(a,initial,n);
        assert(copy_forward(b,a,n)==b&&!memcmp(a,b,n));
        free(a);free(b);
        check(0,8192-n,n);check(0,1,n);check(1,0,n);
    }
    puts("PASS SSE2 alignment, short tails, overlap in both directions and page boundaries");
}
