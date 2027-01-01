// Generate a synthetic DHCP exchange for a locally administered test NIC.
#define main originaltests
#include "wire_test.c"
#undef main
static void writeframe(const UINT8 *frame){
    uint32_t words[4]={0,0,342,342};
    assert(fwrite(words,4,4,stdout)==4);
    assert(fwrite(frame,1,342,stdout)==342);
}
int main(void){
    test_nic();
    uint32_t h[6]={0xa1b2c3d4,0x00040002,0,0,65535,1};
    assert(fwrite(h,4,6,stdout)==6);
    lease_begin(&wired,0x10205060,0);
    for(int i=0;i<2;i++){
        lease_request(tx,mac,&wired);writeframe(tx);
        reply(i?5:2);put32(rx+293,43200);put32(rx+26,0xc0a80101);
        put16(rx+24,0);put16(rx+24,checksum(rx+14,20,0));
        put16(rx+40,checksum(rx+34,308,17+308+be16(rx+26)+be16(rx+28)+be16(rx+30)+be16(rx+32)));
        assert(lease_reply(rx,342,mac,&wired));writeframe(rx);
    }
    return 0;
}
