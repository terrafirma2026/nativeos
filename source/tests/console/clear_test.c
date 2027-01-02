#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "services/console/clear.h"

int main(void){
#if defined(__x86_64__) || defined(__i386__)
    static unsigned char storage[544*1024+64];
    const size_t lengths[]={0,1,7,8,15,16,63,64,65,4095,4096,196896,544*1024};
    for(unsigned i=0;i<sizeof lengths/sizeof *lengths;i++){
        size_t n=lengths[i];
        for(unsigned off=1;off<=32;off++){
            memset(storage,0xa5,n+64);
            ssh_clear(storage+off,n);
            for(size_t j=0;j<n+64;j++)
                assert(storage[j]==(j>=off&&j<off+n?0:0xa5));
        }
    }
    puts("PASS full SSH session wipe and adjacent guards");
#endif
    return 0;
}
