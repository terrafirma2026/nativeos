// On-device catalogue, app selection and recovery. Core 0 owns the snapshot.
// Package names, permissions and file paths are host policy, never file input.
#ifndef NATIVE_STORE_H
#define NATIVE_STORE_H
#include <stddef.h>
#include <stdint.h>
#include "drivers/audio/profile.h"
#include "drivers/audio/filter.h"
#include "list.h"
#ifdef NATIVE_STORE_TEST
#include "test_root.h"
#else
#include "release.h"
#endif

extern int ws_idle(void),ws_stat(const char *,unsigned,unsigned *),ws_close(unsigned);
extern int ws_open(const char *,unsigned,unsigned *),ws_change(unsigned,const char *,const char *);
extern int ws_io(unsigned,int,uint64_t,uint8_t *,unsigned,unsigned *);
extern void ws_save_begin(void),ws_save_end(void);
extern int volume_space(unsigned,uint64_t *,uint64_t *);
extern int native_manifest_valid(const uint8_t *,const uint8_t *);
extern int native_manifest_v3_valid(const uint8_t *,const uint8_t *);
extern int firmware_sha256(const uint8_t *,uintptr_t,const uint8_t *);

_Static_assert(HA_PROFILE_BYTES==32&&HA_FILTER_BYTES==64,"Store audio payloads");
typedef struct {
    uint8_t id[16];
    uint32_t version,kind,arch,abi_min,abi_max,services,dependencies,bytes;
    uint8_t digest[32];
} StoreEntry;
typedef struct {
    uint8_t magic[8];
    uint32_t generation,count;
    uint64_t issued,expires;
    StoreEntry app[STORE_COUNT];
    uint8_t signature[64];
} StoreManifest;
typedef struct { StoreManifest m; uint8_t bytes[STORE_OBJECT+STORE_SOURCE+HA_PROFILE_BYTES+HA_FILTER_BYTES]; } StoreBundle;
typedef struct {
    StoreManifest m;
    uint64_t sequence;
    uint32_t index,removed,crc,reserved;
} StoreReceipt;
_Static_assert(sizeof(StoreEntry)==80&&offsetof(StoreManifest,signature)==352&&
               sizeof(StoreManifest)==416&&sizeof(StoreBundle)==STORE_LIMIT,"catalogue layout");
_Static_assert(sizeof(StoreReceipt)==440,"receipt layout");

static const char *store_status="No catalogue. Import native.cat from USB or Workspace.";
static const char *const store_caches[]={STORE_DIR "/catalog2.0",STORE_DIR "/catalog2.1"};
typedef struct {
    StoreReceipt receipt;
    // A newer signed receipt can survive while its payload is lost. Keep
    // its generation floor and permit replacing only this exact receipt.
    StoreReceipt damaged;
    const uint8_t *installed,*available;
    unsigned slot;
} StoreSelection;
static StoreSelection store_active[STORE_COUNT];
static StoreManifest store_catalog;
static int store_cache_slot=-1;
static unsigned store_busy;
#ifdef NATIVE_TINYCC
static unsigned tiny_installed;
#endif

static int store_message(const char *message,int ok){store_status=message;return ok;}
static unsigned store_installed(unsigned index){
#ifdef NATIVE_TINYCC
    if(index==STORE_TINYCC)return tiny_installed;
#endif
    if(index>=STORE_COUNT)return 0;
    const StoreReceipt *r=&store_active[index].receipt;
    return !r->sequence||r->removed?0:r->m.app[index].version;
}
static unsigned store_available(unsigned index){
#ifdef NATIVE_TINYCC
    if(index==STORE_TINYCC)return 1;
#endif
    return index<STORE_COUNT?store_catalog.app[index].version:0;
}
static const uint8_t *store_payload(unsigned index,unsigned *length){
    *length=0;
    if(index>=STORE_COUNT||!store_installed(index))return NULL;
    *length=store_active[index].receipt.m.app[index].bytes;
    return store_active[index].installed;
}
// Dependencies are signed row bits. Resolve the reachable graph once, in
// topological order, before publishing any changes. No recursion or heap.
typedef struct { unsigned count,index[STORE_COUNT]; } StorePlan;
static int store_plan(const StoreManifest *m,unsigned index,StorePlan *plan){
    plan->count=0;
    if(m->count>STORE_COUNT||index>=m->count)return 0;
    unsigned want=1u<<index,done=0;
    for(unsigned pending=want;pending;){
        unsigned i=__builtin_ctz(pending);
        if(i>=m->count||!m->app[i].version)return 0;
        pending=(pending&(pending-1))|(m->app[i].dependencies&~want);
        want|=m->app[i].dependencies;
    }
    while(done!=want){
        unsigned before=done;
        for(unsigned i=0;i<m->count;i++)if(((want^done)&(1u<<i))&&!(m->app[i].dependencies&~done)){
            plan->index[plan->count++]=i;
            done|=1u<<i;
        }
        if(before==done)return 0;
    }
    return 1;
}
// A corrupt or missing dependency leaves the consumer installed but inert.
// A newer backwards-compatible dependency also satisfies its signed floor.
static int store_ready(unsigned i){
    if(i>=STORE_COUNT||!store_installed(i))return 0;
    const StoreManifest *m=&store_active[i].receipt.m;
    StorePlan plan;
    if(!store_plan(m,i,&plan))return 0;
    for(unsigned k=0;k<plan.count;k++){
        unsigned j=plan.index[k],have=store_installed(j);
        const StoreEntry *a=m->app+j;
        if(have<a->version||(have==a->version&&!eq(a->digest,store_active[j].receipt.m.app[j].digest,32)))return 0;
    }
    return 1;
}
#include "drivers/packages.h"
static int store_signed(const StoreManifest *m){
    int old=m->count==3;
    if(!eq(m->magic,(const uint8_t *)(old?"NCATv2\r\n":"NCATv3\r\n"),8)||m->generation<3||
       (!old&&m->count!=STORE_COUNT)||!m->issued||m->issued>=m->expires)return 0;
    for(unsigned i=0;i<m->count;i++){
        const StoreEntry *a=m->app+i;
        const StoreItem *item=store_items+i;
        if(!eq(a->id,(const uint8_t *)item->id,sizeof a->id)||!a->version||a->kind!=i+1||a->arch!=(i?0u:1u)||
           a->abi_min!=1||a->abi_max!=1||a->services!=item->services||a->dependencies!=item->dependencies||
           !a->bytes||a->bytes>item->cap)return 0;
    }
    if(!old)return native_manifest_v3_valid(store_root,(const uint8_t *)m);
    static const uint8_t blank[sizeof(StoreEntry)];
    if(!eq((const uint8_t *)&m->app[3],blank,sizeof blank))return 0;
    uint8_t v2[336];
    cp(v2,(const uint8_t *)m,272);
    cp(v2+272,m->signature,64);
    return native_manifest_valid(store_root,v2);
}
static int store_fresh(const StoreManifest *m){
    uint64_t now=wall_seconds(ticks());
    return now&&now>=m->issued&&now<m->expires;
}
static int store_schema(unsigned i,const StoreEntry *a,const uint8_t *data){
    if(i==STORE_FILTER)return ha_filter_decode(NULL,data,a->bytes);
    if(i==STORE_AUDIO)return ha_profile_valid(data,a->bytes);
    if(i)return native_c_validate((const char *)data,a->bytes);
    return elapsed_pin(a->version,data,a->bytes)!=NULL;
}
static int store_validate(unsigned i,const StoreEntry *a,const uint8_t *data){
    return firmware_sha256(data,a->bytes,a->digest)&&store_schema(i,a,data);
}
static const uint8_t *store_blob(const StoreBundle *b,unsigned i){
    const uint8_t *p=b->bytes;
    for(unsigned j=0;j<i;j++)p+=b->m.app[j].bytes;
    return p;
}
// Publish only verified bytes. Keep code as a reference to its immutable
// pin. A new catalogue must never replace an installed sample or profile.
static const uint8_t *store_cache(unsigned i,const StoreEntry *a,const uint8_t *src,int available){
    if(!i)return elapsed_pin(a->version,src,a->bytes);
    uint8_t *dst=store_items[i].data+available*(store_items[i].cap+1);
    cp(dst,src,a->bytes);
    dst[a->bytes]=0;
    return dst;
}
static void store_publish(const StoreBundle *b,int slot){
    store_catalog=b->m;
    store_cache_slot=slot;
    for(unsigned i=0;i<STORE_COUNT;i++)
        store_active[i].available=i<b->m.count?store_cache(i,b->m.app+i,store_blob(b,i),1):NULL;
}
// Older catalogues and receipts both omit trailing manifest rows. Move
// the signature and everything after it together, only in private RAM.
static void store_expand(uint8_t *data,unsigned size,unsigned prefix){
    unsigned full=offsetof(StoreManifest,signature);
    __builtin_memmove(data+full,data+prefix,size-prefix);
    zero(data+prefix,full-prefix);
}
static int store_bundle_ok(StoreBundle *b,unsigned size){
    if(size<=336||size>sizeof *b)return 0;
    if(b->m.count==3){
        if(size>6512)return 0;
        store_expand((uint8_t *)b,size,272);
        size+=sizeof(StoreEntry);
    }
    if(size<sizeof b->m||!store_signed(&b->m))return 0;
    unsigned offset=0,available=size-sizeof b->m;
    for(unsigned i=0;i<b->m.count;i++){
        const StoreEntry *entry=b->m.app+i;
        if(entry->bytes>available-offset||!store_validate(i,entry,b->bytes+offset))return 0;
        offset+=entry->bytes;
    }
    return offset==available;
}
static int store_forward(const StoreManifest *from,const StoreManifest *to){
    if(!from->generation)return 1;
    if(to->generation<from->generation)return 0;
    if(to->generation==from->generation)return eq(from->signature,to->signature,64);
    for(unsigned i=0;i<STORE_COUNT;i++){
        const StoreEntry *a=from->app+i,*b=to->app+i;
        if(a->version>b->version||(a->version==b->version&&!eq(a->digest,b->digest,32)))return 0;
    }
    return 1;
}
static int store_accepts(const StoreManifest *to){
    if(!store_forward(&store_catalog,to))return 0;
    for(unsigned i=0;i<STORE_COUNT;i++)
        if(!store_forward(&store_active[i].receipt.m,to)||
           !store_forward(&store_active[i].damaged.m,to))return 0;
    return 1;
}
// 0 means absent, negative means a read or shape error. Check the open
// file's length, so a rename between path lookup and open cannot hide a tail.
// A verification pass compares every byte through one page, even for TinyCC.
static int store_file(const char *path,void *data,unsigned cap,const uint8_t *expected){
    unsigned h,n=0,a[3];
    int rc=ws_open(path,1,&h);
    if(rc)return rc==2?0:-1;
    int ok=!ws_stat(NULL,h,a)&&!a[2]&&a[0]&&a[0]<=cap;
    for(unsigned off=0;ok&&off<a[0];off+=n){
        unsigned size=a[0]-off;
        if(expected&&size>4096)size=4096;
        ok=!ws_io(h,0,off,data,size,&n)&&n==size&&(!expected||eq(data,expected+off,size));
    }
    return ws_close(h)||!ok?-1:(int)a[0];
}
static int store_read(const char *path,void *data,unsigned cap){
    return store_file(path,data,cap,NULL);
}
static int store_folder(const char *path){
    unsigned a[3];
    int rc=ws_stat(path,0,a);
    return rc==2?!ws_change(14,path,NULL):!rc&&(a[1]&0170000)==0040000;
}
// Publish a new sibling only after close and byte-for-byte read-back. A
// previous power cut may have stranded a staging file. Skip existing names
// without truncating them. Only inactive receipt/cache slots are replaced.
static int store_write(const char *path,const void *src,unsigned size,int replace){
    if(!size||size>INT32_MAX)return 0;
    uint8_t check[4096];
    char tmp[112];
    unsigned h,n=0,a[3];
    for(unsigned k=0;;k++){
        if(k==8)return 0;
        number(append_text(append_text(tmp,path),".stage."),k);
        if(ws_stat(tmp,0,a)==2)break;
    }
    if(ws_open(tmp,2|8|32,&h))return 0;
    int rc=ws_io(h,1,0,(uint8_t *)src,size,&n);
    int ok=!ws_close(h)&&!rc&&n==size&&store_file(tmp,check,size,src)==(int)size&&
           (!replace||!ws_change(13,path,NULL))&&!ws_change(18,tmp,path);
    if(!ok)ws_change(13,tmp,NULL);
    return ok;
}
#ifdef NATIVE_TINYCC
static int store_action(unsigned index,unsigned op);
#include "compiler.h"
#endif
static void store_path(char *path,unsigned i,unsigned v,int file){
    char *p=number(append_text(append_text(path,store_items[i].dir),"/v"),v);
    if(file)append_text(p,store_items[i].file);
}
static uint32_t store_crc(const StoreReceipt *r){
    return ~crc_feed(~0u,(const uint8_t *)r,offsetof(StoreReceipt,crc));
}
// 21.0 left exactly one released catalogue. Pin its complete manifest
// including the signature, exclusively for existing receipts. It grants
// no authority to import legacy catalogues or install a driver profile.
static int store_legacy(const StoreManifest *m){
    static const uint8_t digest[32]={
        0x0c,0x26,0x29,0x6c,0x97,0x75,0x1d,0x22,0x0a,0x3e,0x58,0xd1,0x5f,0xb4,0x4c,0x82,
        0x11,0x4e,0x60,0x8b,0x18,0x00,0x33,0x33,0x80,0xc6,0xc3,0x59,0x86,0x6d,0xdb,0xc3
    };
    static const uint8_t blank[2*sizeof(StoreEntry)];
    if(m->count!=2||!eq((const uint8_t *)&m->app[2],blank,sizeof blank))return 0;
    uint8_t old[256];
    cp(old,(const uint8_t *)m,192);
    cp(old+192,m->signature,64);
    return firmware_sha256(old,sizeof old,digest);
}
// Each receipt includes the signed manifest, so removing the USB drive or
// expiring a catalogue cannot prevent a verified installed app from opening.
static int store_record(char *path,unsigned i,unsigned slot,StoreReceipt *r){
    number(append_text(append_text(path,store_items[i].dir),"/state."),slot);
    int n=store_read(path,r,sizeof *r);
    if(n<=0)return n;
    if((n==280&&i<STORE_AUDIO)||(n==360&&i<STORE_FILTER)){
        uint8_t *old=(uint8_t *)r;
        unsigned prefix=n-88;
        if(~crc_feed(~0u,old,n-8)!=u32le(old+n-8)||u32le(old+12)!=(prefix-32)/80)return -1;
        store_expand(old,n,prefix);
        r->crc=store_crc(r);
        n=sizeof *r;
    }
    if(n!=sizeof *r||r->index!=i||i>=r->m.count||!r->sequence||r->removed>1||r->reserved||
       !(store_signed(&r->m)||(i<STORE_AUDIO&&store_legacy(&r->m))))return -1;
    return r->crc==store_crc(r)?1:-2;
}
static void store_restore(unsigned i,uint8_t *data){
    StoreSelection *s=store_active+i;
    StoreReceipt r[2];
    char path[96];
    int ok[2];
    for(unsigned k=0;k<2;k++)ok[k]=store_record(path,i,k,r+k)==1;
    if(ok[0]&&ok[1]&&r[0].sequence==r[1].sequence)return;
    unsigned k=ok[1]&&(!ok[0]||r[1].sequence>r[0].sequence);
    for(unsigned attempt=0;attempt<2;attempt++,k^=1){
        if(!ok[k])continue;
        const StoreEntry *a=r[k].m.app+i;
        if(!r[k].removed){
            store_path(path,i,a->version,1);
            if(store_read(path,data,store_items[i].cap)!=(int)a->bytes||!store_validate(i,a,data)){
                if(!attempt){s->damaged=r[k];s->slot=k;}
                continue;
            }
            s->installed=store_cache(i,a,data,0);
        }
        s->receipt=r[k];s->slot=k;
        return;
    }
}
static void store_load_catalog(StoreBundle *b,const char *path,int slot){
    int n=store_read(path,b,sizeof *b);
    if(n>0&&store_bundle_ok(b,n)&&store_accepts(&b->m))store_publish(b,slot);
}
static void store_init(void){
    zero((uint8_t *)store_active,sizeof store_active);
    zero((uint8_t *)&store_catalog,sizeof store_catalog);
    driver_packages_sync();
    store_cache_slot=-1;
    if(!ws_idle()){store_status="Workspace busy.";return;}
    StoreBundle candidate;
    for(unsigned i=0;i<STORE_COUNT;i++)store_restore(i,candidate.bytes);
    driver_packages_sync();
    store_load_catalog(&candidate,"/workspace/native.cat",-1);
    for(int i=0;i<2;i++)store_load_catalog(&candidate,store_caches[i],i);
    if(!store_catalog.generation)store_status="No valid catalogue. Import native.cat.";
    else store_status=store_fresh(&store_catalog)?"Verified offline catalogue.":"Check clock or import a current catalogue.";
#ifdef NATIVE_TINYCC
    const char *catalog_status=store_status;
    if(tiny_restore())store_status=catalog_status;
#endif
}
// File and HTTPS callers share a private candidate across yielding validation.
// Never hold the workspace lock while reading a removable drive.
static int store_receive(const uint8_t *bytes,unsigned size,int local){
    if(store_busy||!ws_idle())return store_message("Workspace busy. Try again.",0);
    StoreBundle candidate,check;
    store_busy=1;
    if(local){
        unsigned a[3];
        const char *path=ws_stat("/usb/native.cat",0,a)?"/workspace/native.cat":"/usb/native.cat";
        int n=store_read(path,&candidate,sizeof candidate);
        if(n<=0){store_busy=0;return store_message("Cannot read native.cat on USB or Workspace.",0);}
        size=(unsigned)n;
    }else cp((uint8_t *)&candidate,bytes,size);
    int valid=store_bundle_ok(&candidate,size);
    store_busy=0;
    if(!valid)return store_message("Invalid catalogue, signature or application.",0);
    if(!store_fresh(&candidate.m))return store_message("Catalogue expired or clock unavailable.",0);
    if(!store_accepts(&candidate.m))return store_message("Older or conflicting release rejected.",0);
    if(store_cache_slot>=0&&candidate.m.generation==store_catalog.generation)
        return store_message("Catalogue already current.",1);
    if(!ws_idle())return store_message("Workspace busy. Try again.",0);
    store_busy=1;
    ws_save_begin();
    int k=store_cache_slot==0?1:0;
    const char *path=store_caches[k];
    int old=store_folder(STORE_DIR)?store_read(path,&check,sizeof check):-1;
    int ok=old>=0&&(!old||(store_bundle_ok(&check,old)&&store_forward(&check.m,&candidate.m)));
    int compact=candidate.m.count==3;
    // Restore the original signed layout before publishing a compact catalogue.
    if(compact){
        uint8_t *p=(uint8_t *)&candidate;
        __builtin_memmove(p+272,p+offsetof(StoreManifest,signature),size-272);
    }
    ok=ok&&store_write(path,&candidate,size,old!=0)&&store_read(path,&check,sizeof check)==(int)size&&
       eq((const uint8_t *)&check,(const uint8_t *)&candidate,size);
    if(ok&&compact)store_expand((uint8_t *)&candidate,size,272);
    if(ok)store_publish(&candidate,k);
    ws_save_end();
    store_busy=0;
    return ok?store_message("Imported and verified native.cat.",1):
              store_message("Cannot save catalogue. Previous version retained.",0);
}
static inline int store_download(const uint8_t *bytes,unsigned size){
    if(!bytes||size<=336||size>STORE_LIMIT)
        return store_message("Incomplete or oversized catalogue.",0);
    return store_receive(bytes,size,0);
}
static int store_commit(unsigned i,int remove){
    StoreSelection *s=store_active+i;
    StoreReceipt next={.m=remove?s->receipt.m:store_catalog,.sequence=s->receipt.sequence+1,
                       .index=i,.removed=remove};
    if(!next.sequence)return store_message("Generation limit reached.",0);
    if(!remove){
        if(!store_fresh(&next.m))return store_message("Check clock or import a current catalogue.",0);
        if(!store_accepts(&next.m))return store_message("Older or conflicting release rejected.",0);
        if(store_installed(i)==next.m.app[i].version)return store_message("Already installed.",1);
    }
    const StoreEntry item=next.m.app[i];
    char path[96],record[96];
    uint8_t check[STORE_OBJECT];
    if(!store_folder(STORE_DIR)||!store_folder(store_items[i].dir))return store_message("Cannot create app folder.",0);
    unsigned slot=s->receipt.sequence?(s->slot^1):s->slot;
    StoreReceipt prior;
    if(s->receipt.sequence&&(store_record(record,i,s->slot,&prior)!=1||
       !eq((const uint8_t *)&prior,(const uint8_t *)&s->receipt,sizeof prior)))
        return store_message("Installation changed. Restart and retry.",0);
    int old=store_record(record,i,slot,&prior);
    if(old==-1||(old==-2&&!s->receipt.sequence))
        return store_message("Receipt conflict. Check Workspace.",0);
    if(old==1&&prior.sequence>=next.sequence){
        if(!eq((const uint8_t *)&prior,(const uint8_t *)&s->damaged,sizeof prior)||
           prior.sequence==UINT64_MAX)return store_message("Receipt conflict. Check Workspace.",0);
        next.sequence=prior.sequence+1;
        if(remove)next.m=prior.m;
    }
    if(!remove){
        store_path(path,i,item.version,0);
        if(!store_folder(path))return store_message("Cannot create version folder.",0);
        store_path(path,i,item.version,1);
        int bytes=store_read(path,check,STORE_OBJECT);
        const uint8_t *payload=s->available;
        if(!bytes&&store_write(path,payload,item.bytes,0))bytes=store_read(path,check,STORE_OBJECT);
        if(bytes!=(int)item.bytes||!eq(check,payload,item.bytes)||!store_validate(i,&item,check))
            return store_message("App write or verification failed.",0);
    }
    next.crc=store_crc(&next);
    if(!store_write(record,&next,sizeof next,old!=0)||store_record(record,i,slot,&prior)!=1||
       !eq((const uint8_t *)&prior,(const uint8_t *)&next,sizeof next))
        return store_message("Receipt not confirmed. Restart to recover.",0);
    const uint8_t *data=s->installed;
    s->installed=remove?NULL:store_cache(i,&item,check,0);
    s->receipt=next;s->slot=slot;
    zero((uint8_t *)&s->damaged,sizeof s->damaged);
    if(i>=STORE_AUDIO)driver_packages_sync();
    if(remove){
        // Only remove the exact installed file, after the tombstone is durable.
        // Documents, edited copies, and other files in the folder are untouched.
        store_path(path,i,item.version,1);
        if(store_read(path,check,STORE_OBJECT)==(int)item.bytes&&eq(check,data,item.bytes))
            ws_change(13,path,NULL);
        return store_message("Removed. User files kept.",1);
    }
    if(i==STORE_FILTER)return store_message("Filter installed. Activates on a matching audio output.",1);
    if(i==STORE_AUDIO)return store_message("Profile installed. Applies to matching audio previews only.",1);
    return store_message("Installed and verified. Reopen the app.",1);
}
static int store_apply(unsigned index,int remove){
#ifdef NATIVE_TINYCC
    if(index==STORE_TINYCC)return tiny_change(remove);
#endif
    if(remove){
        if(!store_installed(index))return store_message("App is not installed.",0);
        for(unsigned i=0;i<STORE_COUNT;i++)
            if(store_installed(i)&&(store_active[i].receipt.m.app[i].dependencies&(1u<<index)))
                return store_message("Required by an installed package. Remove the dependent first.",0);
        return store_commit(index,1);
    }
    StorePlan plan;
    if(!store_available(index))return store_message("Import a signed catalogue first.",0);
    if(!store_plan(&store_catalog,index,&plan))
        return store_message("Missing or circular package dependency.",0);
    // Each dependency is independently usable and gets a durable receipt
    // before its consumer. A failed consumer can be retried after reboot.
    for(unsigned k=0;k<plan.count;k++){
        unsigned i=plan.index[k];
        if(!store_commit(i,0))return 0;
        if(!store_ready(i))return store_message("Verified dependency unavailable.",0);
    }
    return 1;
}
// Only call on a resumable owner. No firmware calls, download, parsing or
// disk operations run inside the renderer. Fail closed on a shared cursor.
static int store_action(unsigned index,unsigned op){
    if(index>=STORE_ROWS||op<1||op>3)return store_message("Invalid store request.",0);
    if(store_busy||!ws_idle())return store_message("Workspace busy. Try again.",0);
    uint64_t total=0,available=0;
    if(op!=2&&volume_space(0,&total,&available)&&available<STORE_LIMIT+sizeof(StoreReceipt))
        return store_message("Not enough free space in Workspace.",0);
    if(op==3)return store_receive(NULL,0,1);
    store_busy=1;
    ws_save_begin();
    int ok=store_apply(index,op==2);
    ws_save_end();
    store_busy=0;
    return ok;
}
#endif
