#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef size_t UINTN;
#include "network/wire.h"
// Ethernet classic PCAP, little endian. Check the synthetic four-frame exchange.
#include "nic.h"
int main(int argc,char **argv){
    test_nic();
    assert(argc==2);
    FILE *p=fopen(argv[1],"rb"); assert(p);
    uint32_t h[6];assert(fread(h,4,6,p)==6 && h[0]==0xa1b2c3d4 && h[5]==1);
    for(int i=0;i<4;i++){
        assert(fread(h,4,4,p)==4 && h[2]==342 && fread(rx,1,342,p)==342);
        if(i==0)lease_begin(&wired,get32(rx+46),0);
        if(i%2==0){
            assert(lease_request(tx,mac,&wired)==342 && eq(rx,tx,342));
            printf("%s matches byte for byte\n",i?"Request":"Discover");
        }else{
            int ok=lease_reply(rx,342,mac,&wired);
            printf("Frame %d accepted %d, IP %08x, lease %u\n",i+1,ok,wired.addr,wired.lease);
            assert(ok && wired.addr==0xc0a801df && wired.server==0xc0a80101);
        }
        assert(!respond(rx,342));
    }
    assert(wired.lease==43200);
    fclose(p);
}
