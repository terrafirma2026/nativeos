// One interactive transaction. Python keeps the selected disk locked and open.
// Both media hosts require 64-bit file offsets.
#include <unistd.h>
#include "../../boot/disk/plan.h"
_Static_assert(sizeof(off_t)>=8,"large file support required");

static DiskPlan p;
static DiskIO io;
static int fd;
static int load(void *ctx,uint64_t lba,unsigned n,uint8_t *out){
    (void)ctx;
    size_t len=n*io.bytes;
    return pread(fd,out,len,lba*io.bytes)==(ssize_t)len;
}
static int save(void *ctx,uint64_t lba,unsigned n,const uint8_t *in){
    (void)ctx;
    size_t len=n*io.bytes;
    return pwrite(fd,in,len,lba*io.bytes)==(ssize_t)len;
}
static int flush(void *ctx){(void)ctx;return !fsync(fd);}
const char *scan(int file,uint64_t bytes,unsigned sector,int dos){
    fd=file;
    io=(DiskIO){NULL,bytes/sector,load,save,flush,sector};
    return disk_scan_map(&p,&io,dos);
}
int gap(unsigned i,uint64_t *row){
    if(i>=p.slots)return 0;
    row[0]=p.slot[i].first;row[1]=p.slot[i].count;row[2]=p.slot[i].shrink;
    return 1;
}
const char *select_gap(unsigned i,uint64_t sectors,const uint8_t *ids,uint64_t *row){
    const char *err=disk_select(&p,&io,i,sectors,ids,ids+16);
    if(!err){row[0]=p.first;row[1]=p.count;row[2]=p.part;}
    return err;
}
// BIOS stage two must fit wholly in an unused alignment gap. Never take
// another loader's partition, MBR bootstrap, or unpartitioned boot data.
const char *boot_gap(const uint8_t *guid,uint64_t *slot){
    if(p.dos)return "MBR has no GPT boot partition.";
    int preview=guid==NULL;
    if(p.phase!=(preview?DP_SCANNED:DP_SELECTED))return "Select a partition first.";
    DiskMap *m=preview?&p.before:&p.after;
    if(!dp_zero(p.before.mbr,440))return "Existing BIOS boot code. Use UEFI or another disk.";
    uint64_t first=p.blank?dp_table(p.bytes)+2:u64le(m->primary+40),end=disk_mib(p.bytes);
    if(first>=end||end-first<65536/p.bytes)return "No BIOS boot gap.";
    DiskPart *free=NULL;
    for(unsigned i=0;i<DP_ENTRIES;i++){
        DiskPart *e=m->part+i;
        if(preview&&i+1==p.part)continue;
        if(dp_zero(e->type,16)){if(!free)free=e;continue;}
        if(e->first<end||same_bytes(e->type,(const uint8_t*)"Hah!IdontNeedEFI",16))
            return "Existing BIOS partition or occupied alignment gap.";
    }
    if(!free)return "No GPT slot for BIOS boot.";
    for(uint64_t at=first;at<end;){
        unsigned n=DP_SCRATCH/p.bytes;
        if(end-at<n)n=end-at;
        if(!dp_read(&io,at,n,p.scratch)||!dp_zero(p.scratch,n*p.bytes))
            return "BIOS gap contains data.";
        at+=n;
    }
    if(preview)return NULL;
    *free=(DiskPart){.first=first,.last=end-1,.name=u"BIOS boot"};
    __builtin_memcpy(free->type,"Hah!IdontNeedEFI",16);
    __builtin_memcpy(free->guid,guid,16);
    *slot=free-p.after.part+1;
    return dp_finish(&p);
}
const char *edit(unsigned part,uint64_t sectors){return disk_edit(&p,&io,part-1,sectors);}
const char *commit_plan(int undo){return undo?disk_restore(&p,&io):disk_apply(&p,&io);}
