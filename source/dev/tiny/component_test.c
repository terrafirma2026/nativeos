// Exercise the component against an in-memory workspace with injected faults.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tiny.h"
#include "packages/list.h"
static uint8_t original[TINY_PACKAGE_BYTES],disk[TINY_PACKAGE_BYTES],guest[TINY_PACKAGE_BYTES];
static unsigned tiny_installed,store_busy,held,opened,folder,size;
static int missing,busy,readonly,full,fail_stage,short_read;
static int store_message(const char *message,int ok){assert(*message);return ok;}
static int ws_idle(void){return !busy&&!opened;}
static void ws_save_begin(void){assert(!held&&store_busy);held=1;}
static void ws_save_end(void){assert(held&&!opened);held=0;}
static int volume_space(unsigned i,uint64_t *total,uint64_t *available){
    assert(!i);*total=1<<20;*available=full?sizeof disk-1:*total;return 1;
}
static uint64_t pages_get(unsigned n,int flags){
    // Restore reads the old file before Store stages the current package.
    unsigned bytes=store_busy?TINY_PACKAGE_BYTES:size;
    assert(!flags&&n==(bytes+4095)/4096);
    return (uintptr_t)malloc(n*4096);
}
static void pages_put(uint64_t addr){free((void *)(uintptr_t)addr);}
// Check both the pinned digest selection and the exact bytes passed to it.
static int firmware_sha256(const uint8_t *data,uintptr_t n,const uint8_t *pin){
    assert(!opened);
    if(n==316176&&pin[0]==0xa6&&pin[31]==0x95)return data[0]==42;
    if(pin==tiny_digest)return n==sizeof original&&!memcmp(data,original,n);
    if(pin==tiny_rv_digest)return n==TINY_RV_BYTES&&!memcmp(data,original,n);
    return pin==tiny_x64_digest&&n==TINY_X64_BYTES&&!memcmp(data,original+TINY_RV_BYTES,n);
}
static int store_read(const char *path,void *data,unsigned cap){
    assert(path&&cap>=size);memcpy(data,disk,size);return size;
}
static int store_folder(const char *path){
    assert(held);
    if(readonly)return 0;
    if(strcmp(path,STORE_DIR))folder=1;
    return 1;
}
static int store_write(const char *path,const void *src,unsigned n,int replace){
    assert(held&&folder&&replace==!!size&&n==sizeof disk&&*path);
    if(fail_stage)return 0;
    memcpy(disk,src,n);size=n;return 1;
}
static int ws_stat(const char *,unsigned,unsigned *);
static int ws_open(const char *,unsigned,unsigned *);
static int ws_io(unsigned,int,uint64_t,uint8_t *,unsigned,unsigned *);
static int ws_close(unsigned h){assert(h&&opened);opened=0;return 0;}
static int ws_change(unsigned op,const char *path,const char *to){
    assert(held&&op==13&&*path&&!to);size=0;return 0;
}
static int store_action(unsigned index,unsigned op);
#include "packages/compiler.h"
static int ws_stat(const char *path,unsigned h,unsigned *a){
    if(missing)return 4;
    int dir=path&&!strcmp(path,TINY_DIR);
    assert(dir||(path?!strcmp(path,TINY_FILE):h&&opened));
    a[0]=size;a[1]=dir?0040000:0100000;a[2]=0;
    return (dir?folder:size)?0:2;
}
static int ws_open(const char *path,unsigned flags,unsigned *h){
    assert(!strcmp(path,TINY_FILE)&&flags==1&&ws_idle()&&size);*h=opened=1;return 0;
}
static int ws_io(unsigned h,int wr,uint64_t off,uint8_t *data,unsigned n,unsigned *done){
    assert(h&&opened&&!wr&&off+n<=size);
    *done=n-short_read;memcpy(data,disk+off,*done);return 0;
}
static int store_action(unsigned index,unsigned op){
    assert(index==STORE_TINYCC&&(op==1||op==2));
    assert(!store_busy);store_busy=1;ws_save_begin();
    int ok=tiny_change(op==2);
    ws_save_end();store_busy=0;return ok;
}
int main(int argc,char **argv){
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    assert(f&&fread(original,1,sizeof original,f)==sizeof original&&!fclose(f));
    missing=1;assert(!tiny_restore()&&!tiny_installed);missing=0;
    full=1;assert(!tiny_restore()&&!folder);full=0;
    readonly=1;assert(!tiny_restore()&&!size);readonly=0;
    assert(tiny_restore()&&tiny_installed&&!held&&!store_busy);
    size=TINY_PREVIOUS_BYTES;disk[0]=7;
    assert(!tiny_restore()&&!tiny_installed&&disk[0]==7&&size==TINY_PREVIOUS_BYTES);
    disk[0]=42;
    assert(tiny_restore()&&tiny_installed&&size==sizeof original&&!memcmp(disk,original,size));
    busy=1;assert(tiny_load(guest,0));busy=0;
    short_read=1;assert(tiny_load(guest,0)&&!opened);short_read=0;
    assert(tiny_restore()&&tiny_installed);
    for(int cross=0;cross<2;cross++){
        assert(!tiny_load(guest,cross));
        disk[cross?TINY_RV_BYTES:0]^=1;
        assert(tiny_load(guest,cross)&&!opened&&!tiny_installed);
        assert(store_action(STORE_TINYCC,1)&&!tiny_load(guest,cross));
    }
    assert(store_action(STORE_TINYCC,2)&&!size&&tiny_restore()&&!tiny_installed&&tiny_load(guest,0));
    fail_stage=1;assert(!store_action(STORE_TINYCC,1)&&!tiny_installed&&!size&&!held&&!store_busy);fail_stage=0;
    assert(store_action(STORE_TINYCC,1)&&!tiny_load(guest,1)&&!opened&&!held);
    puts("PASS TinyCC workspace failures, guest verification, persistent removal and offline repair");
}
