// GPT and BIOS primary MBR disks. All LBAs and caller-visible counts are sectors.
// The media host binds each call to the original locked disk descriptor.
// Inspect -> select -> confirm in the UI -> apply. Neither inspection nor
// selection issues writes. A plan is single-use after the first write.
#ifndef NATIVE_DISK_PLAN_H
#define NATIVE_DISK_PLAN_H
#include "mbr.h"

typedef struct {
    void *ctx;
    uint64_t blocks;
    int (*read)(void *,uint64_t,unsigned,uint8_t *);
    int (*write)(void *,uint64_t,unsigned,const uint8_t *);
    int (*flush)(void *);
    unsigned bytes;
} DiskIO;
typedef struct {
    uint8_t type[16],guid[16];
    uint64_t first,last,attributes;
    uint16_t name[36];
} DiskPart;
_Static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__&&sizeof(DiskPart)==128&&
               offsetof(DiskPart,first)==32&&offsetof(DiskPart,name)==56,"GPT entry layout");
typedef struct {
    uint64_t first,count;
    unsigned shrink;           // Existing partition number, 0 for a gap.
    uint32_t proof;            // FAT metadata as seen during discovery.
} DiskGap;
enum { DP_ENTRIES=128, DP_SCRATCH=65536 };
typedef struct {
    uint8_t mbr[DISK_MAX_SECTOR],primary[DISK_MAX_SECTOR];
    union { uint8_t entries[16384]; DiskPart part[DP_ENTRIES]; };
    uint8_t backup[DISK_MAX_SECTOR];
} DiskMap;
typedef struct {
    struct { uint8_t boot[DISK_MAX_SECTOR],info[DISK_MAX_SECTOR]; } record[2];
    uint32_t data,spc,used,highest,proof,capacity;
} DiskFat;
typedef struct {
    uint64_t blocks,first,count,old_first,old_count,new_count;
    uint8_t guid[16];
    unsigned bytes,blank,slots,part,resize,dos;
    DiskGap slot[2*DP_ENTRIES];
    DiskMap before,after;
    DiskFat original,resized;
    uint32_t seal;
    unsigned phase;
    _Alignas(4096) uint8_t scratch[DP_SCRATCH];
} DiskPlan;
enum { DP_SCANNED=1, DP_SELECTED, DP_SAVED, DP_STOPPED };
static const uint8_t dp_esp[16]={0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,
                                 0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b};
static const uint8_t dp_data[16]={0xa2,0xa0,0xd0,0xeb,0xe5,0xb9,0x33,0x44,
                                  0x87,0xc0,0x68,0xb6,0xb7,0x26,0x99,0xc7};
static inline void dp_put32(uint8_t *b,uint32_t n){
    for(unsigned i=0;i<4;i++)b[i]=(uint8_t)(n>>(i*8));
}
static inline void dp_put64(uint8_t *b,uint64_t n){
    dp_put32(b,(uint32_t)n);dp_put32(b+4,(uint32_t)(n>>32));
}
static uint32_t dp_crc(const void *p,unsigned n){return ~crc_feed(~0u,p,n);}
static uint32_t dp_seal(const DiskPlan *p){return dp_crc(p,offsetof(DiskPlan,seal));}
static int dp_read(const DiskIO *io,uint64_t lba,unsigned n,uint8_t *b){
    return n&&n<=DP_SCRATCH/io->bytes&&lba<io->blocks&&n<=io->blocks-lba&&io->read(io->ctx,lba,n,b);
}
static int dp_same(DiskPlan *p,const DiskIO *io,uint64_t lba,unsigned n,const uint8_t *b){
    return dp_read(io,lba,n,p->scratch)&&same_bytes(p->scratch,b,n*io->bytes);
}
// UEFI 2.10 §5.3. A hybrid MBR, orphaned entry data or disagreeing GPT
// copies require recovery outside this installer. Never guess which wins.
static int dp_check_headers(const DiskMap *m,uint64_t blocks,unsigned bytes){
    const uint8_t *a=m->mbr+446;
    if(u16le(m->mbr+510)!=0xaa55||a[0]||a[4]!=0xee||u32le(a+8)!=1||
       u32le(a+12)!=(blocks-1<UINT32_MAX?(uint32_t)(blocks-1):UINT32_MAX)||!dp_zero(a+16,48))return 0;
    uint32_t crc=dp_crc(m->entries,sizeof m->entries);
    for(unsigned copy=0;copy<2;copy++){
        const uint8_t *h=copy?m->backup:m->primary;
        if(!dp_header_valid(h,blocks,bytes,copy)||u32le(h+20)||u32le(h+88)!=crc||
           !dp_zero(h+92,bytes-92))return 0;
    }
    return same_bytes(m->primary+40,m->backup+40,32);
}
static inline uint64_t dp_down(uint64_t a,unsigned align){return a&~(uint64_t)(align-1);}
static void dp_add(DiskPlan *p,uint64_t start,uint64_t end,unsigned shrink,uint32_t proof){
    unsigned align=disk_mib(p->bytes);
    uint64_t first=dp_down(start+align-1,align),limit=dp_down(end,align);
    if(first>=limit||limit-first<disk_min(p->bytes))return;
    uint64_t length=limit-first;
    if(length>UINT32_MAX)length=dp_down(UINT32_MAX,align);
    p->slot[p->slots++]=(DiskGap){first,length,shrink,proof};
}
#include "fat_tail.h"

// Read each GPT region once. The array is always 16 KiB, while the MBR
// and both headers each occupy one logical block.
static int dp_map(DiskPlan *p,const DiskIO *io,DiskMap *load,const DiskMap *check){
    unsigned bytes=p->bytes,n=dp_table(bytes);
    uint8_t *b=p->scratch;
    if(p->dos){
        if(bytes!=512||!dp_read(io,0,1,b)||!mbr_valid(b,p->blocks))return 0;
        if(!load)return same_bytes(check->mbr,b,512);
        // Present the four primary slots to the existing extent and FAT planner.
        __builtin_memcpy(load->mbr,b,512);
        dp_put64(load->primary+40,63);
        dp_put64(load->primary+48,p->blocks-1);
        load->primary[56]=1;
        for(unsigned i=0;i<4;i++){
            const uint8_t *r=b+446+16*i;
            if(!r[4])continue;
            DiskPart *e=load->part+i;
            e->first=u32le(r+8);e->last=e->first+u32le(r+12)-1;
            e->guid[1]=i+1;
            if(r[4]==11||r[4]==12)__builtin_memcpy(e->type,dp_data,16);
            else e->type[0]=r[4];
        }
        return 1;
    }
    if(!dp_read(io,0,n+2,b))return 0;
    if(load){
        __builtin_memcpy(load->mbr,b,bytes);
        __builtin_memcpy(load->primary,b+bytes,bytes);
        __builtin_memcpy(load->entries,b+2*bytes,16384);
        check=load;
    }else if(!same_bytes(check->mbr,b,bytes)||!same_bytes(check->primary,b+bytes,bytes)||
             !same_bytes(check->entries,b+2*bytes,16384))return 0;
    if(!dp_read(io,p->blocks-n-1,n+1,b)||!same_bytes(check->entries,b,16384))return 0;
    if(load)__builtin_memcpy(load->backup,b+16384,bytes);
    return load||same_bytes(check->backup,b+16384,bytes);
}
static const char *disk_scan_map(DiskPlan *p,const DiskIO *io,unsigned dos){
    if(!p)return "No space for a disk plan.";
    __builtin_memset(p,0,sizeof *p);
    if(!io||!io->read||!disk_sector_ok(io->bytes))return "Unsupported logical sector size.";
    p->dos=dos;
    unsigned bytes=p->bytes=io->bytes,tail=dp_table(bytes)+1;
    uint64_t blocks=p->blocks=io->blocks;
    if(blocks<disk_min(bytes)+disk_mib(bytes)+tail||blocks>UINT64_MAX/bytes)
        return "Unsupported disk size.";
    DiskMap *m=&p->before;
    if(!dp_map(p,io,m,NULL))return dos?"Invalid primary MBR layout.":"Cannot read both matching GPT tables.";
    if(dp_zero((const uint8_t *)m,sizeof *m)){
        // Only a candidate. Check the ENTIRE medium before offering to save.
        p->blank=1;p->part=1;dp_add(p,tail+1,blocks-tail,0,0);
    }else{
        if(!dos&&!dp_check_headers(m,blocks,bytes))return "Unsupported or damaged GPT or protective MBR.";
        uint8_t order[DP_ENTRIES];
        unsigned used=0;
        uint64_t lo=u64le(m->primary+40),hi=u64le(m->primary+48);
        for(unsigned i=0;i<(dos?4:DP_ENTRIES);i++){
            const DiskPart *e=m->part+i;
            if(dp_zero(e->type,16)){
                if(!dp_zero((const uint8_t *)e,sizeof *e))return "Unallocated GPT entry contains metadata.";
                if(!p->part)p->part=i+1;
                continue;
            }
            uint64_t a=e->first,b=e->last;
            if(a<lo||b>hi||a>b||dp_zero(e->guid,16)||same_bytes(e->guid,m->primary+56,16))
                return "Invalid GPT partition range or identity.";
            for(unsigned j=0;j<used;j++){
                const DiskPart *v=m->part+order[j];
                if(same_bytes(v->guid,e->guid,16))return "Duplicate GPT partition identity.";
                if(a<=v->last&&b>=v->first)return "Overlapping GPT partitions.";
            }
            unsigned j=used++;
            while(j&&m->part[order[j-1]].first>a){order[j]=order[j-1];j--;}
            order[j]=(uint8_t)i;
        }
        if(p->part){
            uint64_t next=lo;
            for(unsigned j=0;j<used;j++){
                const DiskPart *e=m->part+order[j];
                dp_add(p,next,e->first,0,0);
                next=e->last+1;
            }
            dp_add(p,next,hi+1,0,0);
            // Show existing free extents before any plan that needs a resize.
            for(unsigned j=0;j<used;j++){
                const DiskPart *e=m->part+order[j];
                if(!same_bytes(e->type,dp_data,16)||e->attributes)continue;
                uint64_t first=e->first,end=e->last+1;
                if(end-first<2*disk_min(bytes)||end-first>UINT32_MAX)continue;
                DiskFat f;
                if(!dp_fat(p,io,first,end-first,&f))continue;
                dp_add(p,first+dp_minimum(&f,bytes),end,order[j]+1,dp_crc(&f,sizeof f));
            }
        }
    }
    p->seal=dp_seal(p);p->phase=DP_SCANNED;
    return NULL;
}
static inline const char *disk_scan(DiskPlan *p,const DiskIO *io){return disk_scan_map(p,io,0);}
#include "commit.h"
#endif
