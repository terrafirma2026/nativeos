// In-memory block device only. Every fault below is injected in a callback.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "boot/disk/plan.h"

enum { DP_BATCH=128, DP_MIN=131072, DP_TABLE=32, BASE=2048, LENGTH=393216, END=BASE+LENGTH, BLOCKS=END+33, FAT=3072, DATA=32+2*FAT };
static uint8_t *image;
static DiskPlan plan,review;
static const uint8_t did[16]={1},pid[16]={2};
static unsigned reads,writes,flushes,fail_at;
static uint64_t log_lba[32];
enum { OK, WRITE, PARTIAL, FLUSH, READBACK, FOREIGN };
static int fault;

static uint8_t *sector(uint64_t lba){
    assert(lba<BLOCKS);
    return image+lba*512;
}
static int trip(int stage){
    if(stage!=fault||writes!=fail_at)return 0;
    fault=OK;
    return 1;
}
static int read_disk(void *ctx,uint64_t lba,unsigned n,uint8_t *out){
    assert(ctx==image&&n&&n<=DP_BATCH&&lba+n<=BLOCKS);
    reads++;
    if(trip(READBACK))return 0;
    memcpy(out,sector(lba),n*512);
    return 1;
}
static int write_disk(void *ctx,uint64_t lba,unsigned n,const uint8_t *in){
    assert(ctx==image&&writes<32&&n&&n<=DP_TABLE&&lba+n<=BLOCKS);
    log_lba[writes++]=lba;
    if(trip(WRITE))return 0;
    if(trip(PARTIAL)){memcpy(sector(lba),in,512);return 0;}
    memcpy(sector(lba),in,n*512);
    if(trip(FOREIGN))sector(lba)[120]^=1;
    return 1;
}
static int flush_disk(void *ctx){
    assert(ctx==image);flushes++;
    return !trip(FLUSH);
}
static DiskIO io={NULL,BLOCKS,read_disk,write_disk,flush_disk,512};
static void blank_test(void){
    io.blocks=BASE+DP_MIN+33;
    assert(!disk_scan(&plan,&io)&&plan.blank&&plan.slots==1);
    assert(reads==2); // One read for each complete GPT region.
    sector(io.blocks-2)[511]=1;
    assert(disk_scan(&review,&io)&&!writes);
    sector(io.blocks-2)[511]=0;
    assert(disk_apply(&plan,&io)&&!writes);
    assert(disk_select(&plan,&io,0,DP_MIN,did,did));
    sector(BASE+1000)[5]=1;
    assert(disk_select(&plan,&io,0,DP_MIN,pid,did)&&!writes);
    sector(BASE+1000)[5]=0;
    assert(!disk_select(&plan,&io,0,DP_MIN,pid,did));
    sector(BASE+1000)[5]=1;
    assert(disk_apply(&plan,&io)&&!writes);
    sector(BASE+1000)[5]=0;
    assert(!disk_scan(&plan,&io)&&!disk_select(&plan,&io,0,DP_MIN,pid,did));
    assert(!disk_apply(&plan,&io)&&writes==5&&log_lba[4]==0);
    assert(!disk_scan(&review,&io)&&!review.blank&&!review.slots);
    assert(!disk_restore(&plan,&io)&&dp_zero(image,34*512));
    io.blocks=BLOCKS;
}

static void entry(unsigned i,const uint8_t *type,unsigned id,uint64_t start,uint64_t end){
    uint8_t *e=review.after.entries+i*128;
    memcpy(e,type,16);dp_put32(e+16,id);
    dp_put64(e+32,start);dp_put64(e+40,end-1);
}
static void publish(void){
    DiskMap *m=&review.after;
    uint32_t crc=dp_crc(m->entries,sizeof m->entries);
    for(unsigned i=0;i<2;i++){
        uint8_t *h=i?m->backup:m->primary;
        dp_put32(h+88,crc);dp_put32(h+16,gpt_checksum(h,92));
        memcpy(sector(i?BLOCKS-1:1),h,512);
        memcpy(sector(i?END:2),m->entries,sizeof m->entries);
    }
    memcpy(image,m->mbr,512);
    writes=flushes=0;
}
static void init_map(void){
    memset(&review,0,sizeof review);
    review.blocks=BLOCKS;review.bytes=512;
    dp_init(&review,did);
}
static void gap_test(void){
    init_map();
    // Unordered entries, first free record in slot 2.
    entry(0,dp_esp,3,END-BASE,END);
    entry(2,dp_data,4,BASE+DP_MIN,2*BASE+DP_MIN);
    publish();
    image[466]=7;assert(disk_scan(&plan,&io));publish(); // hybrid
    sector(END)[0]^=1;assert(disk_scan(&plan,&io));publish();
    sector(1)[16]^=1;assert(disk_scan(&plan,&io));publish();
    sector(BLOCKS-1)[16]^=1;assert(disk_scan(&plan,&io));publish();
    sector(2)[0]^=1;sector(END)[0]^=1;assert(disk_scan(&plan,&io));publish();
    entry(0,dp_esp,4,END-BASE,END);publish();assert(disk_scan(&plan,&io));
    entry(0,dp_esp,3,END-BASE,END+1);publish();assert(disk_scan(&plan,&io));
    entry(0,dp_esp,3,BASE,END);publish();assert(disk_scan(&plan,&io));
    entry(0,dp_esp,3,END-BASE,END);publish();
    assert(!disk_scan(&plan,&io)&&plan.slots==2&&plan.part==2);
    assert(disk_select(&plan,&io,1,DP_MIN+1,pid,NULL));
    assert(disk_select(&plan,&io,1,DP_MIN,review.after.entries+16,NULL));
    assert(!disk_select(&plan,&io,1,DP_MIN,pid,NULL));
    assert(disk_select(&plan,NULL,1,DP_MIN,pid,NULL)&&disk_apply(&plan,&io)&&!writes);
    assert(!disk_select(&plan,&io,1,DP_MIN,pid,NULL));
    plan.first--;assert(disk_apply(&plan,&io)&&!writes);plan.first++;
    sector(END)[32]^=1;assert(disk_apply(&plan,&io)&&!writes);publish();
    assert(!disk_scan(&plan,&io)&&!disk_select(&plan,&io,1,DP_MIN,pid,NULL));
    assert(plan.first==2*BASE+DP_MIN&&plan.count==DP_MIN&&!plan.resize);
    assert(!disk_apply(&plan,&io)&&writes==4&&flushes>=5);
    assert(!memcmp(sector(2),review.after.entries,128));
    assert(!memcmp(sector(2)+256,review.after.entries+256,DP_TABLE*512-256));
    const uint8_t *e=sector(2)+128;
    assert(u64le(e+32)==plan.first&&u64le(e+40)+1==plan.first+DP_MIN);
    assert(!memcmp(e,dp_esp,16)&&!memcmp(e+16,pid,16));
    assert(!u64le(e+48)&&!memcmp(e+56,u"NativeOS",18)&&dp_zero(e+74,54));
    sector(1)[56]^=1;assert(disk_restore(&plan,&io)&&writes==4);
}

static void mark(unsigned c,uint32_t value){
    for(unsigned i=0;i<2;i++)dp_put32(sector(BASE+32+i*FAT)+c*4,value);
}
static void populate(void){
    init_map();entry(0,dp_data,3,BASE,END);publish();
    uint8_t *b=sector(BASE),*s=sector(BASE+1);
    memcpy(b+3,"MSWIN4.1",8);
    b[0]=0xeb;b[1]=0x58;b[2]=0x90;b[12]=2;b[13]=1;b[14]=32;b[16]=2;b[21]=0xf8;
    dp_put32(b+28,BASE);dp_put32(b+32,LENGTH);dp_put32(b+36,FAT);dp_put32(b+44,2);
    b[48]=1;b[50]=6;b[66]=0x29;memcpy(b+82,"FAT32   ",8);b[510]=0x55;b[511]=0xaa;
    dp_put32(s,0x41615252);dp_put32(s+484,0x61417272);
    dp_put32(s+488,LENGTH-DATA-2);dp_put32(s+492,4);dp_put32(s+508,0xaa550000);
    memcpy(sector(BASE+6),b,1024);
    mark(0,0xffffff8);mark(1,0xfffffff);mark(2,0xfffffff);mark(3,0xfffffff);
    uint8_t *dir=sector(BASE+DATA);
    memcpy(dir,"CANARY  TXT",11);dir[11]=32;dir[26]=3;dir[28]=5;
    memcpy(dir+512,"hello",5);
}
static void resize_test(void){
    uint8_t *b=sector(BASE);
    populate();
    dp_put32(b+32,LENGTH-1);memcpy(sector(BASE+6),b,512);
    assert(!disk_scan(&plan,&io)&&!plan.slots);
    populate();
    sector(BASE+7)[0]^=1;assert(!disk_scan(&plan,&io)&&!plan.slots);sector(BASE+7)[0]^=1;
    sector(BASE+6)[510]^=1;assert(!disk_scan(&plan,&io)&&!plan.slots);sector(BASE+6)[510]^=1;
    mark(2,2);assert(!disk_scan(&plan,&io)&&!plan.slots);mark(2,0xfffffff);
    uint8_t *root=sector(BASE+DATA);
    memcpy(root,"efi        ",11);
    assert(!disk_scan(&plan,&io)&&!plan.slots);
    populate();
    entry(0,dp_esp,3,BASE,END);publish();assert(!disk_scan(&plan,&io)&&!plan.slots);
    entry(0,dp_data,3,BASE,END);review.after.entries[48]=1;publish();
    assert(!disk_scan(&plan,&io)&&!plan.slots);
    review.after.entries[48]=0;publish();
    memcpy(b+3,"NTFS    ",8);memcpy(sector(BASE+6),b,512);
    assert(!disk_scan(&plan,&io)&&!plan.slots);
    populate();
    sector(BASE+32+FAT)[16]=1;assert(!disk_scan(&plan,&io)&&!plan.slots);
    mark(4,0);mark(1,0x7ffffff);assert(!disk_scan(&plan,&io)&&!plan.slots);
    mark(1,0xfffffff);mark(LENGTH-DATA,0xfffffff);
    assert(!disk_scan(&plan,&io)&&!plan.slots);
    mark(LENGTH-DATA,0);
    assert(!disk_scan(&plan,&io)&&plan.slots==1&&plan.slot[0].shrink==1);
    mark(4,0xfffffff);assert(disk_select(&plan,&io,0,DP_MIN,pid,NULL));mark(4,0);
    root[0]^=1;assert(disk_select(&plan,&io,0,DP_MIN,pid,NULL));root[0]^=1;
    assert(!disk_select(&plan,&io,0,DP_MIN,pid,NULL)&&!writes);
    mark(4,0xfffffff);assert(disk_apply(&plan,&io)&&!writes);mark(4,0);
    assert(!disk_scan(&review,&io)&&!disk_select(&review,&io,0,DP_MIN,pid,NULL));
    assert(review.first==END-DP_MIN&&review.new_count==LENGTH-DP_MIN);
    for(int stage=WRITE;stage<=READBACK;stage++)for(fail_at=1;fail_at<=8;fail_at++){
        plan=review;writes=0;fault=stage;
        const char *error=disk_apply(&plan,&io);
        assert(error&&strstr(error,"restored")&&fault==OK&&dp_verify(&plan,&io,0));
        assert(!memcmp(sector(BASE+DATA+1),"hello",5));
    }
    plan=review;writes=0;
    const uint64_t order[]={BASE+7,BASE+6,BASE+1,BASE,END,BLOCKS-1,2,1};
    assert(!disk_apply(&plan,&io)&&writes==8&&!memcmp(log_lba,order,sizeof order));
    assert(!disk_scan(&review,&io));
    const DiskPart *e=review.before.part;
    assert(!memcmp(e[0].type,dp_data,16)&&e[0].first==BASE&&e[0].last+1==plan.first);
    assert(!memcmp(e[1].type,dp_esp,16)&&e[1].first==plan.first&&e[1].last+1==END);
    assert(u32le(b+32)==LENGTH-DP_MIN&&!memcmp(b,sector(BASE+6),1024));
    assert(u32le(b+512+488)==LENGTH-DP_MIN-DATA-2);
    assert(!memcmp(sector(BASE+DATA+1),"hello",5));
    memset(sector(plan.first),0xab,512); // Simulate failed formatting in the free tail.
    memset(plan.scratch,0xcd,sizeof plan.scratch);
    assert(!disk_restore(&plan,&io)&&dp_verify(&plan,&io,0));
    assert(writes==16&&!memcmp(log_lba+8,order+4,4*sizeof *order)&&
           !memcmp(log_lba+12,order,4*sizeof *order));
    assert(!disk_scan(&plan,&io)&&!disk_select(&plan,&io,0,DP_MIN,pid,NULL));
    fault=FOREIGN;fail_at=1;writes=0;
    const char *err=disk_apply(&plan,&io);
    assert(err&&strstr(err,"uncertain")&&writes==1);
}

static void edit_test(void){
    populate();
    DiskIO changed=io;
    changed.bytes=520;
    assert(disk_scan(&plan,&changed));
    assert(!disk_scan(&plan,&io));
    assert(!disk_edit(&plan,&io,0,LENGTH-DP_MIN));
    changed.bytes=4096;
    assert(disk_apply(&plan,&changed)&&!writes);
    assert(!disk_apply(&plan,&io)&&writes==8);
    assert(!disk_scan(&plan,&io));
    assert(disk_edit(&plan,&io,0,LENGTH+1));
    // Expansion must reserve GPT space before changing FAT, and a failure
    // must restore the smaller filesystem and map, including both mirrors.
    for(unsigned i=1;i<=8;i++){
        assert(!disk_scan(&plan,&io)&&!disk_edit(&plan,&io,0,LENGTH));
        writes=0;fail_at=i;fault=FLUSH;
        assert(disk_apply(&plan,&io)&&fault==OK&&dp_verify(&plan,&io,0));
        assert(log_lba[0]==END);
    }
    writes=0;
    assert(!disk_scan(&plan,&io)&&!disk_edit(&plan,&io,0,LENGTH));
    assert(!disk_apply(&plan,&io)&&!disk_restore(&plan,&io));
    assert(!disk_scan(&plan,&io)&&!disk_edit(&plan,&io,0,0));
    writes=0;
    sector(1)[56]^=1;
    assert(disk_apply(&plan,&io)&&!writes);
    sector(1)[56]^=1;
    assert(!disk_scan(&plan,&io)&&!disk_edit(&plan,&io,0,0));
    assert(!disk_apply(&plan,&io)&&writes==4&&!disk_restore(&plan,&io));
    assert(!memcmp(sector(BASE+DATA+1),"hello",5));
    puts("PASS geometry changes, stale delete, FAT growth faults and restoration");
}

static void mbr_test(void){
    populate();
    uint8_t *a=image+446;
    memset(image,0,BASE*512);
    image[510]=0x55;image[511]=0xaa;
    dp_put32(image+440,1234);
    a[0]=128;dp_put32(a+8,BASE);dp_put32(a+12,LENGTH);
    const uint8_t excluded[]={5,15,0x85,0xee,0x42,0xfd};
    for(unsigned i=0;i<sizeof excluded;i++){
        a[4]=excluded[i];
        assert(disk_scan_map(&plan,&io,1));
    }
    a[4]=12;
    memcpy(a+16,a,16);a[16]=0;
    assert(disk_scan_map(&plan,&io,1)); // overlap
    memset(a+16,0,16);
    uint8_t original[512];memcpy(original,image,512);
    for(unsigned step=0;step<=5;step++){
        writes=0;fault=OK;
        assert(!disk_scan_map(&plan,&io,1)&&plan.slots==1&&plan.slot[0].shrink==1);
        assert(!disk_select(&plan,&io,0,DP_MIN,pid,NULL));
        if(step){
            fault=FLUSH;fail_at=step;
            assert(disk_apply(&plan,&io));
        }else{
            assert(!disk_apply(&plan,&io)&&writes==5&&log_lba[4]==0);
            assert(!memcmp(image,original,451)&&u32le(a+12)==LENGTH-DP_MIN);
            assert(a[20]==0xef&&u32le(a+24)==END-DP_MIN&&u32le(a+28)==DP_MIN);
            assert(!disk_restore(&plan,&io));
        }
        assert(!memcmp(original,image,512)&&u32le(sector(BASE)+32)==LENGTH);
    }
    puts("PASS MBR primary slots, overlap and hybrid refusal, FAT32 shrink and rollback");
}

int main(void){
    assert(dp_crc("123456789",9)==0xcbf43926);
    io.ctx=image=calloc(BLOCKS,512);
    assert(image);
    blank_test();gap_test();resize_test();edit_test();mbr_test();
    free(image);
    puts("PASS GPT and FAT32 plans, stale media, verified saves, 32 I/O faults and guarded recovery");
}
