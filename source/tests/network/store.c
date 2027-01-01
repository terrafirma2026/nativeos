// Linux host fixture. Run only from packages/check.sh's empty temporary tree.
// Use the production libsodium and BearSSL routines and the same package and C parsers.
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "filesystem/volume.h"
#include "apps/pins.h"
#include "dev/cc.h"
#define store_root release_root
#include "packages/release.h"
#undef store_root

static uint64_t now=1200,remaining_space=1<<20;
static unsigned checkpoints,held,refresh_status;
static uint64_t ticks(void){return now;}
static uint64_t wall_seconds(uint64_t n){return n;}
void device_turn(void){checkpoints++;}
void lab_fault(void){abort();}
static int eq(const uint8_t *a,const uint8_t *b,size_t n){return !memcmp(a,b,n);}
static void cp(uint8_t *a,const uint8_t *b,size_t n){memcpy(a,b,n);}
static void zero(uint8_t *a,size_t n){memset(a,0,n);}
static char *append_text(char *p,const char *s){while(*s)*p++=*s++;*p=0;return p;}
static char *number(char *p,unsigned v){if(v>=10)p=number(p,v/10);*p++='0'+v%10;*p=0;return p;}
#include "packages/store.h"
#include "services/reports/format.h"
#include "services/reports/store.h"

static FILE *file;
static int busy,short_write;
static const char *reject_path;
static const char *local(const char *path){
    assert(path&&(!strncmp(path,"/workspace/",11)||!strncmp(path,"/usb/",5))&&!strstr(path,".."));
    return path+1;
}
int ws_idle(void){return !file&&!busy;}
void ws_save_begin(void){assert(!held);held=1;}
void ws_save_end(void){assert(held&&!file);held=0;}
int volume_space(unsigned i,uint64_t *total,uint64_t *available){
    assert(!i);*total=1<<20;*available=remaining_space;return 1;
}
int ws_change(unsigned op,const char *name,const char *to){
    assert(held);
    if(op==18){
        assert(to&&access(local(to),F_OK));
        return rename(local(name),local(to))?4:0;
    }
    assert(!to);
    if(op==14)return mkdir(local(name),0700)?4:0;
    assert(op==13);
    return unlink(local(name))?4:0;
}
int ws_stat(const char *path,unsigned h,unsigned *a){
    struct stat st;
    if(h?fstat(fileno(file),&st):stat(local(path),&st))return errno==ENOENT?2:4;
    a[0]=st.st_size;a[1]=st.st_mode;a[2]=0;
    return 0;
}
int ws_open(const char *path,unsigned flags,unsigned *h){
    assert(!file);
    if(flags!=1){
        assert(held);
        if(reject_path&&strstr(path,reject_path))return 4;
    }
    file=fopen(local(path),flags==1?"rb":flags&32?"wbx":"wb");
    if(!file)return errno==ENOENT?2:4;
    *h=1;
    return 0;
}
int ws_io(unsigned h,int wr,uint64_t off,uint8_t *data,unsigned n,unsigned *done){
    assert(file&&h==1&&!off);
    if(wr&&short_write){short_write=0;n--;}
    *done=wr?fwrite(data,1,n,file):fread(data,1,n,file);
    return 0;
}
int ws_close(unsigned h){
    assert(file&&h==1);
    int rc=fclose(file);
    file=NULL;
    return rc;
}
static void put(const char *path,const char *text){
    FILE *f=fopen(path,"wb");assert(f);
    assert(fwrite(text,1,strlen(text),f)==strlen(text)&&!fclose(f));
}
static void select_file(const char *src,const char *dest){
    FILE *f=fopen(src,"rb"),*g=fopen(dest,"wb");assert(f&&g);
    int byte;
    while((byte=fgetc(f))!=EOF)assert(fputc(byte,g)!=EOF);
    assert(!fclose(f)&&!fclose(g));
}
int main(void){
    StoreManifest graph={.count=4};
    StorePlan plan;
    for(unsigned i=0;i<4;i++)graph.app[i].version=1;
    graph.app[0].dependencies=6;graph.app[1].dependencies=graph.app[2].dependencies=8;
    assert(store_plan(&graph,0,&plan)&&plan.count==4&&plan.index[0]==3&&plan.index[3]==0);
    graph.app[3].dependencies=1;
    assert(!store_plan(&graph,0,&plan));
    graph.app[3].dependencies=16;
    assert(!store_plan(&graph,0,&plan));
    graph.app[3].dependencies=0;graph.app[2].version=0;
    assert(!store_plan(&graph,0,&plan));
    puts("PASS dependency order, shared prerequisite, cycles, missing and out-of-range rows");
    assert(!mkdir("workspace",0700)&&!mkdir("usb",0700));
    store_init();
    assert(!store_available(0)&&!store_action(0,1)&&!store_action(0,3));
    StoreBundle shipped;
    select_file("release.cat","usb/native.cat");
    int count=store_read("/usb/native.cat",&shipped,sizeof shipped);
    assert(count>416&&native_manifest_v3_valid(release_root,(const uint8_t *)&shipped.m));
    for(unsigned i=0;i<STORE_COUNT;i++)
        assert(store_validate(i,shipped.m.app+i,store_blob(&shipped,i)));
    assert(!store_download(NULL,0)&&!store_download((const uint8_t *)&shipped,STORE_LIMIT+1));
    assert(!store_download((const uint8_t *)&shipped,count)); // Test root differs.
    count=store_read("/workspace/absent",&shipped,sizeof shipped);
    assert(!count&&!store_bundle_ok(&shipped,count));
    select_file("v2.cat","usb/native.cat");
    count=store_read("/usb/native.cat",&shipped,sizeof shipped);
    assert(count>416&&store_bundle_ok(&shipped,count));
    assert(!store_bundle_ok(&shipped,count-1));
    shipped.bytes[0]^=1;
    assert(!store_bundle_ok(&shipped,count));
    puts("PASS catalogue reader rejects missing, truncated and changed payloads");
    assert(!unlink("usb/native.cat"));
    select_file("v1.cat","workspace/native.cat");
    store_init();
    assert(store_available(0)==1&&store_available(1)==1&&!store_installed(0));
    remaining_space=1;
    assert(!store_action(0,1));remaining_space=1<<20;
    busy=1;assert(!store_action(0,1));busy=0;
    short_write=1;assert(!store_action(0,1)&&!store_installed(0));
    assert(store_action(0,1)&&store_installed(0)==1);
    assert(store_action(0,1)&&store_installed(0)==1);
    unsigned len;
    const uint8_t *bytes=store_payload(0,&len);
    assert(bytes==elapsed_v1&&len==sizeof elapsed_v1);
    assert(store_action(1,1));
    bytes=store_payload(1,&len);
    NativeCResult result;
    assert(bytes&&!bytes[len]&&native_c_run((const char *)bytes,len,&result)&&result.value==55);
    puts("PASS offline install, busy volume, short writes, app pins and runnable bounded Counter");
    const char *bad[]={"trailing.cat","short.cat","forged.cat","dependency.cat","missing-dependency.cat",
                       "filter-op.cat","filter-twice.cat","filter-range.cat",
                       "corrupt.cat","foreign.cat","invalid-c.cat","invalid-profile.cat"};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
        select_file(bad[i],"usb/native.cat");
        assert(!store_action(0,3)&&store_available(0)==1);
    }
    select_file("v2.cat","usb/native.cat");
    now=0;assert(!store_action(0,3));now=2000;assert(!store_action(0,3));now=1200;
    short_write=1;assert(!store_action(0,3)&&store_available(0)==1);
    assert(store_action(0,3)&&store_available(0)==2&&store_installed(0)==1);
    assert(store_payload(0,&len)==elapsed_v1&&store_active[0].available==elapsed_v2);
    assert(store_payload(1,&len)==bytes&&bytes!=store_active[1].available);
    assert(!unlink("usb/native.cat"));
    store_init();
    assert(store_available(0)==2&&store_installed(0)==1);
    assert(!store_action(0,3)); // Stale workspace seed.
    reject_path="/state.1";
    assert(!store_action(0,1)&&store_installed(0)==1);
    store_init();
    assert(store_installed(0)==1&&store_available(0)==2);
    reject_path=NULL;
    put("workspace/.native-apps/elapsed/state.1.stage.0","interrupted write");
    assert(store_action(0,1)&&store_installed(0)==2);
    assert(!access("workspace/.native-apps/elapsed/state.1.stage.0",F_OK));
    bytes=store_payload(0,&len);
    assert(bytes==elapsed_v2&&len==sizeof elapsed_v2);
    select_file("downgrade.cat","usb/native.cat");
    assert(!store_action(0,3)&&store_available(0)==2);
    select_file("reissued.cat","usb/native.cat");
    count=store_read("/usb/native.cat",&shipped,sizeof shipped);
    assert(count>0&&store_download((const uint8_t *)&shipped,count)&&store_available(0)==2);
    assert(store_action(0,3));
    puts("PASS authenticated USB refresh, downgrade refusal, ABI policy, interrupted activation and restart");
    assert(store_available(2)==1&&!store_installed(2)&&!ha_caps.speakers);
    reject_path="/hdafilter/state.";
    assert(!store_action(3,1)&&store_ready(2)&&!store_installed(3)&&!ha_filter_loaded());
    reject_path=NULL;
    store_init();
    assert(store_action(3,1)&&store_ready(3)&&ha_filter_loaded()&&ha_filter.pin[1].in==10);
    assert(!store_action(2,2)&&store_installed(2)&&ha_filter_loaded());
    assert(!unlink("workspace/.native-apps/alc255/v1/preview.dat"));
    store_init();
    assert(!ha_filter_loaded()&&!store_ready(3)&&store_installed(3)&&!store_installed(2));
    assert(store_action(3,1)&&store_ready(3)&&ha_filter_loaded());
    store_init();
    assert(store_ready(3)&&ha_filter.pin[0].in==9&&ha_filter.pin[1].out==9);
    assert(store_action(3,2)&&!ha_filter_loaded()&&store_ready(2));
    puts("PASS signed HDA filter, automatic dependency installation, outage, repair and protected removal");
    assert(store_action(2,1)&&ha_caps.speakers==30&&ha_caps.headphones==20);
    select_file("profile-update.cat","usb/native.cat");
    assert(store_action(0,3)&&store_available(2)==2&&store_installed(2)==1);
    assert(ha_caps.speakers==30);
    reject_path="/state.1";
    assert(!store_action(2,1)&&ha_caps.speakers==30);
    reject_path=NULL;
    store_init();
    assert(store_installed(2)==1&&ha_caps.headphones==20);
    assert(store_action(2,1)&&ha_caps.speakers==20&&ha_caps.headphones==15);
    store_init();
    assert(store_installed(2)==2&&ha_caps.speakers==20);
    select_file("profile-rollback.cat","usb/native.cat");
    assert(!store_action(0,3)&&store_installed(2)==2);
    select_file("profile-conflict.cat","usb/native.cat");
    assert(!store_action(0,3)&&store_available(2)==2);
    put("workspace/.native-apps/alc255/v2/preview.dat","tamper");
    store_init();
    assert(store_installed(2)==1&&ha_caps.speakers==30);
    assert(store_action(2,2)&&!ha_caps.headphones&&!ha_caps.speakers);
    assert(!access("workspace/.native-apps/alc255/v2/preview.dat",F_OK));
    store_init();
    assert(!store_installed(2)&&!ha_caps.speakers&&!ha_caps.headphones);
    puts("PASS signed ALC255 policy, interrupted update, immutable versions and recovery");
    assert(!unlink("usb/native.cat"));
    now=2001;
    store_init();
    assert(store_installed(0)==2&&store_installed(1)==1);
    put("workspace/notes.c","user file");
    put("workspace/.native-apps/counter/v1/other.c","user copy");
    assert(store_action(1,2)&&!store_installed(1)&&!store_payload(1,&len)&&!len);
    assert(!store_action(1,1)); // Expiry blocks fresh activation, never an installed launch.
    store_init();
    assert(!store_installed(1)&&store_installed(0)==2);
    assert(!access("workspace/notes.c",F_OK)&&!access("workspace/.native-apps/counter/v1/other.c",F_OK));
    now=1200;
    unsigned char msg[512];
    uint8_t row;
    const char request[]="  update\tcounter  ";
    assert(lab_store_parse(request,sizeof request-1,&row)==1&&row==1);
    assert(lab_store_parse("remove counter\0x",16,&row)<0);
    assert(lab_store_parse("install tinycc",14,&row)==1&&row==STORE_TINYCC);
    assert(lab_store(row,1,msg,sizeof msg)<0); // Recognized, unavailable on this build.
    refresh_status=0;
    count=lab_store(1,1,msg,sizeof msg);
    assert(count>0&&(unsigned)count<sizeof msg&&refresh_status);
    msg[count]=0;
    assert(strstr((char *)msg,"elapsed | installed v2")&&strstr((char *)msg,"counter | installed v1"));
    assert(!strstr((char *)msg,"tinycc")&&lab_store(0,0,msg,5)==5);
    assert(!store_action(4,1)&&!store_action(0,10)&&!store_payload(4,&len));
    put("workspace/.native-apps/elapsed/v2/elapsed.o","tampered");
    store_init();
    assert(store_installed(0)==1&&store_installed(1)==1);
    assert(!store_action(0,1)); // Never overwrite a foreign file on repair.
    assert(checkpoints&&!file&&!held&&!store_busy);
    puts("PASS removal preserves user files, expiry preserves launch, tampered newest generation falls back");
    assert(!chdir("previous"));
    store_init();
    assert(!store_available(0)&&store_installed(0)==2);
    assert(store_action(0,3)&&store_available(2)==1&&!store_available(3));
    store_init();
    assert(store_available(0)==2&&store_action(1,1)&&!store_action(3,1));
    assert(store_action(0,2)&&!store_installed(0));
    select_file("../v2.cat","usb/native.cat");
    assert(store_action(0,3)&&store_available(3)==1);
    store_init();
    assert(!store_installed(0)&&store_installed(1)&&store_action(3,1)&&store_ready(3));
    puts("PASS v21.1 receipts, compact catalogue import, cache restoration and v3 migration");
    select_file("../filter-update.cat","usb/native.cat");
    assert(store_action(3,3)&&store_available(3)==2&&store_installed(3)==1);
    reject_path="/hdafilter/state.";
    assert(!store_action(3,1)&&store_installed(2)==2&&store_installed(3)==1);
    reject_path=NULL;
    store_init();
    assert(store_ready(3)&&ha_filter.pin[0].in==9&&ha_caps.speakers==20);
    assert(store_action(3,1)&&store_installed(3)==2&&ha_filter.pin[0].gain==64);
    assert(!unlink("workspace/.native-apps/alc255/v2/preview.dat"));
    store_init();
    assert(store_installed(2)==1&&store_installed(3)==2&&!ha_filter_loaded());
    assert(store_action(3,1)&&store_ready(3)&&store_installed(2)==2&&ha_filter.pin[1].gain==64);
    puts("PASS interrupted filter upgrade, signed dependency version floor and repeatable repair");
    assert(!chdir("../legacy"));
    store_init();
    assert(!store_available(0)&&store_installed(0)==2&&!store_installed(2)&&!ha_caps.speakers);
    assert(!store_action(0,3));
    assert(store_action(0,2)&&!store_installed(0));
    store_init();
    assert(!store_installed(0));
    puts("PASS v21.0 receipt recovery and removal without accepting legacy downloads");
}
