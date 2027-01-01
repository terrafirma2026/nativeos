// Offline coverage of the outbound Ethernet path and fixed HTTP framing.
#include <stdio.h>
#include <assert.h>
#include "network/https/response.h"
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef size_t UINTN;
#include "network/wire.h"
static uint8_t tx[1514],rx[1514];
static uint64_t tick,hz=1000;
static uint64_t ticks(void){return tick;}
static int tick_before(uint64_t a,uint64_t b){return (int64_t)(a-b)<0;}
static unsigned sends;
static uint8_t *tx_buffer(void){return tx;}
static int send(size_t n){assert(n==42);sends++;return 1;}
#include "network/web_route.h"
#include "network/host.h"
NetworkHost net_host;
#include "network/app_route.h"
static unsigned resolved;
static int bound(unsigned proto,unsigned port){return proto==17&&port==8080;}
static void answer(unsigned ip){resolved=ip;}
static void app_test(void){
    wired.route.mask=0xffffff00;
    net_host.bound=bound;net_host.resolved=answer;
    unsigned hop=0,ip=0x0a000208,initial=sends;
    assert(lab_neighbor(ip,&hop)==0&&hop==ip&&sends==initial+1);
    assert(!lab_neighbor(ip,&hop)&&sends==initial+1);
    memcpy(rx,tx,42);cp(rx,mac,6);cp(rx+32,mac,6);rx[11]=8;cp(rx+22,rx+6,6);
    put16(rx+20,2);put32(rx+28,ip);put32(rx+38,wired.addr);
    rx[32]^=1;assert(!app_input(rx,42)&&!resolved);rx[32]^=1;
    assert(!app_input(rx,42)&&resolved==ip&&lab_neighbor(ip,&hop)==1);
    put16(rx+12,0x800);zero(rx+14,28);rx[14]=0x45;rx[23]=17;
    put16(rx+16,28);put32(rx+26,ip);put32(rx+30,wired.addr);
    put16(rx+24,checksum(rx+14,20,0));put16(rx+34,60000);put16(rx+36,8080);
    assert(app_input(rx,42)==28);
    put16(rx+36,2222);assert(!app_input(rx,42));
    cp(tx,rx,42);put32(tx+26,wired.addr);put32(tx+30,ip);put16(tx+34,8080);
    assert(app_output(tx,28)&&eq(tx,rx+6,6));
    put32(tx+30,UINT32_MAX);
    assert(app_output(tx,28)&&eq(tx,broadcast,6));
    assert(lab_neighbor(UINT32_MAX,&hop)==1);
    assert(!lab_neighbor(0xc0000263,&hop)&&hop==wired.route.gateway);
    assert(lab_neighbor(0x7f000001,&hop)<0);
    tick+=61000;
    assert(!lab_neighbor(ip,&hop)&&hop==ip);
    puts("PASS application port admission, ARP resolution, expiry, gateway and UDP broadcast");
}
static void route_test(void){
    wired.addr=0x0a00020f;mac[0]=2;mac[5]=15;
    assert(!web_network());
    wired.route=(LeaseRoute){0xffffff00,0x0a000202,0x0a000203};
    assert(web_network()&&lab_web_route(wired.route.dns,0)==0);
    assert(sends==1&&get32(tx+38)==wired.route.dns);
    assert(!lab_web_route(wired.route.dns,0)&&sends==1);
    memcpy(rx,tx,42);cp(rx,mac,6);cp(rx+32,mac,6);rx[11]=3;cp(rx+22,rx+6,6);
    put16(rx+20,2);put32(rx+28,wired.route.dns);put32(rx+38,wired.addr+1);
    assert(!web_input(rx,42)&&!outbound.link.ready);
    put32(rx+38,wired.addr);assert(!web_input(rx,42)&&outbound.link.ready);
    assert(lab_web_route(wired.route.dns,0)==1);
    tx[14]=0x45;tx[23]=17;put32(tx+26,wired.addr);put32(tx+30,wired.route.dns);
    put16(tx+34,60000);put16(tx+36,53);assert(web_output(tx,28));
    cp(rx,mac,6);rx[11]=2; // Resolver returns through a different router.
    put16(rx+12,0x800);zero(rx+14,20);rx[14]=0x45;rx[23]=17;
    put16(rx+16,48);put32(rx+26,wired.route.dns);put32(rx+30,wired.addr);
    put16(rx+24,checksum(rx+14,20,0));put16(rx+34,53);put16(rx+36,60000);
    assert(web_input(rx,62)==48);rx[37]++;assert(!web_input(rx,62));rx[37]--;
    rx[6]|=1;assert(!web_input(rx,62));
    assert(!lab_web_route(0xc0000201,54321)&&get32(tx+38)==wired.route.gateway);
    assert(!web_output(tx,40));
    for(int i=0;i<2;i++){tick+=hz;assert(!lab_web_route(0xc0000201,54321));}
    tick+=hz;assert(lab_web_route(0xc0000201,54321)==-1&&sends==4);
    assert(lab_web_route(0x7f000001,1234)==-1);
    assert(lab_web_route(0xe0000001,1234)==-1);
    assert(lab_web_route(0x0a0002ff,1234)==-1);
    wired.route.mask=0xff00ffff;assert(!web_network());
}
static void headers_test(void){
    for(unsigned size=STORE_LIMIT;size<=STORE_LIMIT+1;size++){
        WebBody b={0};
        char line[64];
        int len=snprintf(line,sizeof line,"HTTP/1.1 200 OK\r\nContent-Length: %u\r\n\r\n",size);
        assert(web_bytes(&b,(const uint8_t *)line,len)==(size==STORE_LIMIT?0:-1));
    }
    static const char h[]="HTTP/1.1 200 OK\r\nOther: abc\r\ncOntent-LenGth: 336\r\n\r\n";
    unsigned n=sizeof h-1+336;
    uint8_t raw[600]={0};
    memcpy(raw,h,sizeof h-1);
    for(unsigned i=sizeof h-1;i<n;i++)raw[i]=(uint8_t)i;
    for(unsigned i=1;i<n;i++){
        WebBody b={0};
        assert(!web_bytes(&b,raw,i));
        assert(web_bytes(&b,raw+i,n-i)==1);
        assert(web_complete(&b)&&b.length==336&&!memcmp(b.raw,raw+sizeof h-1,336));
        assert(web_bytes(&b,raw,1)<0);
    }
    uint8_t full[HEADER_LIMIT+STORE_LIMIT+1];
    int k=snprintf((char *)full,sizeof full,"HTTP/1.1 200 OK\r\nContent-Length: %u\r\nX: ",STORE_LIMIT);
    memset(full+k,'a',HEADER_LIMIT-4-k);
    memcpy(full+HEADER_LIMIT-4,"\r\n\r\n",4);
    memset(full+HEADER_LIMIT,0xa5,STORE_LIMIT+1);
    WebBody exact={0},extra={0},long_header={0};
    assert(web_bytes(&exact,full,sizeof full-1)==1&&web_complete(&exact));
    assert(!memcmp(exact.raw,full+HEADER_LIMIT,STORE_LIMIT));
    assert(web_bytes(&extra,full,sizeof full)<0);
    full[HEADER_LIMIT-1]='x';
    assert(web_bytes(&long_header,full,HEADER_LIMIT)<0);
    const char *bad[]={
        "HTTP/1.1 301 Moved\r\nContent-Length: 336\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 336\r\nContent-Length: 336\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 336\r\nTransfer-Encoding: chunked\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 336\r\nContent-Encoding: gzip\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 99999999999\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: +336\r\n\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 12\r\n\r\n",
        "HTTP/1.1 200 OK\r\n\r\n"
    };
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        WebBody b={0};assert(web_bytes(&b,(const uint8_t *)bad[i],strlen(bad[i]))<0);
    }
}
WebBody web_response;
static const char *store_status;
static unsigned refresh_status,store_busy,imports,clears;
void native_tls_clear(void){clears++;}
static void store_download(const uint8_t *p,unsigned n){
    assert(web_state==WEB_READY&&n==336&&p==web_response.raw&&p[0]==9);
    imports++;
}
#include "network/web.h"
static void delivery_test(void){
    wired.route.mask=0xffffff00;web_online=1;
    web_request();assert(web_state==WEB_PENDING&&lab_web_start()==wired.route.dns);
    assert(web_state==WEB_ACTIVE&&!lab_web_start());
    web_response=(WebBody){.length=336,.size=335};
    lab_web_finish(0);
    assert(web_state==WEB_IDLE&&clears==1&&!imports);
    web_request();assert(lab_web_start());
    web_response.size++;web_response.raw[0]=9;
    lab_web_finish(0);
    web_request();assert(web_state==WEB_READY&&!lab_web_start()&&clears==2);
    web_commit();assert(imports==1&&web_state==WEB_IDLE);
    web_request();assert(lab_web_start());lab_web_finish(3);
    assert(web_state==WEB_IDLE&&imports==1&&clears==3);
}
int main(void){
    route_test();app_test();headers_test();delivery_test();
    puts("PASS ARP retries, asymmetric DNS return, source port checks and fragmented HTTPS responses");
}
