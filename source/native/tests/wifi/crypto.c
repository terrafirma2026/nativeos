// Known WPA2 vector and independent HMAC, AES-KW and AES-CCM fixtures.
#include <assert.h>
#include <stdio.h>
#include "drivers/network/wifi/crypto.c"
void device_turn(void){}
int main(void){
    uint8_t k[32],zero[48]={0},out[48];
    for(unsigned i=0;i<32;i++)k[i]=i;
    assert(wifi_pmk("IEEE","password",out));
    assert(!memcmp(out,"\xf4\x2c\x6f\xc5\x2d\xf0\xeb\xef\x9e\xbb\x4b\x90\xb3\x8a\x5f\x90"
                       "\x2e\x83\xfe\x1b\x13\x5a\x70\xe2\x3a\xed\x76\x2e\x97\x10\xa1\x2e",32));
    assert(!wifi_pmk("IEEE","short",out)&&!memcmp(out,zero,32));
    assert(!wifi_pmk("","password",out));
    wifi_ptk(k,k,zero,zero,k,out);
    assert(!memcmp(out,"\x64\x20\xc5\x3a\xb3\xbb\xb6\xb9\x98\x78\x4b\x1b\x1d\xbf\xaa\xaf"
                       "\x4d\x71\x41\x73\xd0\xce\x35\x37\x48\x03\x6a\x48\xd8\x27\x4c\x59"
                       "\x4f\xc3\xe4\x66\xfe\x72\x02\xc3\x2b\xf2\x82\xa8\x04\xab\x5a\x5b",48));
    uint8_t msg[99]={0};
    assert(wifi_mic(k,msg,99,0)&&wifi_mic(k,msg,99,1));
    assert(!memcmp(msg+81,"\xa6\x7c\x8e\x08\xce\x4f\xde\x77\x72\x07\xaa\xba\x31\x65\x73\xac",16));
    msg[98]++;
    assert(!wifi_mic(k,msg,99,1)&&!wifi_mic(k,msg,98,0));
    uint8_t wrap[]="\x93\x5a\x3e\xb1\x01\xc3\x4a\xdd\x02\x5e\x17\x0b\x46\xff\x0d\xb2"
                     "\x3e\x5c\x2f\xae\x8c\x8f\x83\x70";
    assert(wifi_unwrap(k,wrap,24,out)&&!memcmp(out,k,16));
    wrap[0]++;
    assert(!wifi_unwrap(k,wrap,24,out)&&!memcmp(out,zero,16));
    assert(!wifi_unwrap(k,wrap,23,out));
    uint8_t data[13]="hello";
    assert(wifi_ccmp(k,zero,zero,22,data,5,0));
    assert(!memcmp(data,"\x17\x83\x8b\x96\x04\x9b\x14\x6f\x4f\xd7\x2c\x74\xf5",13));
    assert(wifi_ccmp(k,zero,zero,22,data,5,1)&&!memcmp(data,"hello",5));
    assert(wifi_ccmp(k,zero,zero,24,data,5,0));
    data[12]++;
    assert(!wifi_ccmp(k,zero,zero,24,data,5,1)&&!memcmp(data,zero,5));
    assert(!wifi_ccmp(k,zero,zero,21,data,5,0));
    puts("PASS WPA2 PMK, PTK, MIC, AES key unwrap, CCMP and invalid inputs");
}
