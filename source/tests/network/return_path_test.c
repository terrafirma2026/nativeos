// The simulated stack accepts a new connection from a different interface.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef size_t UINTN;
#include "network/wire.h"
#include "network/return_path.h"
#include "nic.h"
static void syn(unsigned hop,unsigned port){
    zero(rx,54);cp(rx,mac,6);rx[6]=2;rx[11]=hop;
    put16(rx+12,0x800);rx[14]=0x45;put16(rx+16,40);rx[22]=64;rx[23]=6;
    put32(rx+26,0xc0000201);put32(rx+30,wired.addr);
    put16(rx+24,checksum(rx+14,20,0));put16(rx+34,port);put16(rx+36,2222);
    rx[46]=0x50;rx[47]=2;
    assert(tcp_input(rx,54)==40);
}
static int reply(unsigned port,unsigned flags){
    UINT8 *ip=tx+14;zero(ip,40);
    ip[0]=0x45;ip[9]=6;put32(ip+12,wired.addr);put32(ip+16,0xc0000201);
    put16(ip+20,2222);put16(ip+22,port);ip[33]=flags;
    return tcp_output(tx,40);
}
int main(void){
    test_nic();wired.addr=0xc0000202;
    lab_listen();assert(!reply(1234,0x12));
    syn(81,1234);
    assert(!reply(1235,0x12)&&!reply(1234,0x10));
    assert(reply(1234,0x12)&&tx[5]==81);
    syn(82,1235);assert(reply(1235,0x12)&&tx[5]==82);
    syn(83,1236);assert(!reply(1236,0x12));
    syn(84,1234);assert(reply(1234,0x12)&&tx[5]==81);
    assert(reply(1234,0x10)&&tx[5]==81);
    assert(reply(1235,0x10)&&tx[5]==82);
    lab_keep_path(0xc0000201,1235);
    assert(!reply(1234,0x10)&&reply(1235,0x10)&&tx[5]==82);
    syn(85,1236);assert(reply(1236,0x12)&&tx[5]==85);
    lab_keep_path(0xc0000201,1236);
    assert(!reply(1235,0x10)&&reply(1236,0x10)&&tx[5]==85);
    lab_listen();assert(!reply(1234,0x10));
    assert(!reply(1236,0x10));
    syn(82,1234);assert(reply(1234,0x12)&&tx[5]==82);
    puts("PASS Ethernet replies follow two independent accepted connections and reset per listener");
}
