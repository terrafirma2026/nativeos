// Early boot has no dispatcher. The runtime path yields after each 256 bytes.
#include <bearssl.h>
#include <string.h>
extern void device_turn(void);
void boot_image_sha256(const uint8_t *data,size_t n,uint8_t *out){
    br_sha256_context h;
    br_sha256_init(&h);
    br_sha256_update(&h,data,n);
    br_sha256_out(&h,out);
}
int firmware_sha256(const uint8_t *data,size_t n,const uint8_t *expected){
    br_sha256_context h;
    uint8_t digest[32];
    br_sha256_init(&h);
    while(n>256){
        br_sha256_update(&h,data,256);
        data+=256;n-=256;
        device_turn();
    }
    br_sha256_update(&h,data,n);
    br_sha256_out(&h,digest);
    return !memcmp(digest,expected,sizeof digest);
}
