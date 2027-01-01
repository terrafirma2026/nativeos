// Multi-turn exFAT walk with a nested directory, cross-sector entry,
// contiguous file and a non-word-aligned bitmap spanning two loads.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "filesystem/fatfs/ff.h"
enum { USB_MOUNTS=1, BITS=270003, DB=5000 };
static FATFS usb_fs[1]={{.fs_type=FS_EXFAT,.n_fatent=BITS+2,.csize=1,
    .fatbase=1,.fsize=3000,.database=DB,.dirbase=2,.bitbase=DB+1}};
static int usb_ready[1]={1};
static struct {int nt,dirty,failed;} media[1];
static int volume_busy(unsigned p){assert(p==2);return 0;}
static unsigned reads,sectors,active;
static uint32_t fat[4096];
static uint8_t data[78*512];
static int slice_io(unsigned i,int write,uint32_t s,unsigned n,uint8_t *buf){
    assert(!i&&!write&&n);
    if(s>=DB+1&&s<DB+67)sectors+=n;
    else{assert(n==1);reads++;}
    if(s>=DB){
        assert((s-DB+n)*512<=sizeof(data));
        memcpy(buf,data+(s-DB)*512,n*512);
    }else{
        assert(s&&s*512<=sizeof(fat));
        memcpy(buf,fat+(s-1)*128,512);
    }
    return 1;
}
void *native_pages(unsigned n){assert(!active);active=1;return malloc(n*4096);}
void native_release(void *p){assert(active);active=0;free(p);}
#define VOLUME_LIVE(id,fail) ((void)0) /* Isolated single-volume fixture. */
#include "filesystem/exfat_check.h"
static void extent(uint8_t *p,uint32_t c,uint64_t bytes){
    memcpy(p+20,&c,4);memcpy(p+24,&bytes,8);
}
static void entry(uint8_t *p,int dir,unsigned c,unsigned clusters){
    memset(p,0,96);
    p[0]=0x85;p[1]=2;p[4]=dir?16:0;
    p[32]=0xc0;p[33]=3;p[35]=1;
    extent(p+32,c,clusters*512);
    p[64]=0xc1;p[66]='a';
    uint16_t check=0;
    for(unsigned b=0;b<96;b++)if(b!=2&&b!=3)
        check=(uint16_t)(((check>>1)|(check<<15))+p[b]);
    memcpy(p+2,&check,2);
}
static unsigned out[8];
static int step(void){
    reads=sectors=0;
    int rc=ws_audit(0,out);
    assert(reads<=8&&sectors<=64&&(!reads||!sectors));
    assert(auditing(2)==!rc&&active==!rc);
    return rc;
}
static void scan(int result){
    memset(out,0xff,sizeof(out));
    unsigned turns=0;
    int rc;
    do{assert(++turns<32);rc=step();}while(!rc);
    assert(rc==result);
    if(result<0)assert(out[2]==UINT32_MAX);
    else assert(turns>=10);
}
int main(void){
    fat[2]=fat[68]=fat[69]=fat[4000]=UINT32_MAX;
    for(unsigned c=3;c<68;c++)fat[c]=c+1;
    data[0]=0x81;extent(data,3,(BITS+7)/8);
    data[32]=0x82;extent(data+32,69,512);
    entry(data+64,1,70,10);
    entry(data+160,0,1880,1);
    uint8_t *child=data+68*512,*map=data+512;
    memset(child,1,9*512);
    entry(child+9*512-32,0,80,1800);
    for(unsigned c=2;c<=1880;c++)map[(c-2)/8]|=1u<<((c-2)%8);
    map[3998/8]|=1u<<(3998%8);
    map[BITS/8]=0xf8; // Padding must never count as allocated clusters.
    scan(1);
    assert(out[0]==3&&out[1]==1879&&out[2]==1&&out[3]==4000);
    assert(out[4]==UINT32_MAX&&out[5]==1881&&out[6]==512);
    data[66]^=1;scan(-1);data[66]^=1;
    map[78/8]^=1u<<(78%8);scan(-1);map[78/8]^=1u<<(78%8);
    fat[3]=3;scan(-1);fat[3]=4;
    assert(!step());audit->removed=1;
    assert(step()==-1&&!reads&&!sectors);
    assert(!step());ws_audit_cancel();ws_audit_cancel();
    assert(!active&&!audit);
    puts("PASS USB exFAT turn bounds, nested entries, orphans, corruption and cancellation");
}
