// Only the partition end changes, never the start. Both FATs stay put,
// as do the start sector, root cluster, all chains and every file byte.
// Only Basic Data partitions with no GPT attributes reach this code.
static uint64_t dp_minimum(const DiskFat *f,unsigned bytes){
    // Retain more than the FAT32 type threshold and a complete last cluster.
    uint64_t keep=f->highest>65542?f->highest:65542;
    uint64_t sectors=f->data+keep*f->spc;
    return sectors<disk_min(bytes)?disk_min(bytes):sectors;
}
// A Basic Data type alone does not rule out a boot or recovery volume.
// Walk the FAT32 root, refusing ambiguous, incomplete or oversized roots.
static int dp_data_root(DiskPlan *p,const DiskIO *io,uint64_t first,DiskFat *f){
    static const char system_names[][9]={"EFI     ","BOOT    ","BOOTMGR ","RECOVERY","WINDOWS "};
    const uint8_t *b=f->record[0].boot;
    uint32_t c=u32le(b+44),budget=4096,proof=f->proof;
    int end=0;
    while(c>=2&&c<=f->highest+1&&budget>=f->spc){
        uint64_t rel=f->data+(uint64_t)(c-2)*f->spc;
        if(!dp_read(io,first+rel,f->spc,p->scratch))return 0;
        budget-=f->spc;
        proof=crc_feed(proof,p->scratch,f->spc*io->bytes);
        for(unsigned off=0;!end&&off<f->spc*io->bytes;off+=32){
            const uint8_t *e=p->scratch+off;
            if(!e[0]){end=1;break;}
            if(e[0]==0xe5||e[11]&8)continue; // deleted, volume label or LFN
            uint8_t name[8];
            for(unsigned i=0;i<8;i++)name[i]=e[i]>='a'&&e[i]<='z'?e[i]-32:e[i];
            for(unsigned i=0;i<sizeof system_names/sizeof *system_names;i++)
                if(same_bytes(name,(const uint8_t *)system_names[i],8))return 0;
            uint32_t start=((uint32_t)u16le(e+20)<<16)|u16le(e+26);
            if(!start&&!(e[11]&16)&&!u32le(e+28))continue;
            if(start<2||start>f->highest+1||start==c)return 0;
        }
        if(!dp_read(io,first+u16le(b+14)+c/(io->bytes/4),1,p->scratch))return 0;
        c=u32le(p->scratch+c%(io->bytes/4)*4)&0x0fffffff;
        if(c>=0x0ffffff8){f->proof=proof;return 1;}
    }
    return 0;
}
static int dp_fat(DiskPlan *p,const DiskIO *io,uint64_t first,uint64_t count,DiskFat *f){
    unsigned bytes=io->bytes,per=bytes/4;
    if(count<disk_min(bytes)||count>UINT32_MAX||first>io->blocks||count>io->blocks-first)return 0;
    __builtin_memset(f,0,sizeof *f);
    const uint8_t *b=f->record[0].boot;
    if(!dp_read(io,first,1,f->record[0].boot)||!dp_read(io,first+1,1,f->record[0].info)||(b[0]!=0xe9&&(b[0]!=0xeb||b[2]!=0x90))||
       same_bytes(b+3,(const uint8_t *)"NTFS    ",8)||same_bytes(b+3,(const uint8_t *)"EXFAT   ",8)||
       same_bytes(b+3,(const uint8_t *)"-FVE-FS-",8)||b[65]||
       u16le(b+510)!=0xaa55||!same_bytes(b+82,(const uint8_t *)"FAT32   ",8)||
       u16le(b+11)!=bytes||u16le(b+14)<8||b[16]!=2||u16le(b+17)||u16le(b+19)||
       b[21]!=0xf8||u16le(b+22)||(u32le(b+28)&&u32le(b+28)!=first)||
       u16le(b+40)||u16le(b+42)||u16le(b+48)!=1||u16le(b+50)!=6||
       (b[66]!=0x29&&b[66]!=0x28)||!dp_read(io,first+6,1,f->record[1].boot)||
       !dp_read(io,first+7,1,f->record[1].info)||
       !same_bytes(f->record[1].boot,b,bytes))return 0;
    uint32_t total=u32le(b+32),size=u32le(b+36),root=u32le(b+44),reserved=u16le(b+14);
    uint64_t data=reserved+2ull*size;
    f->spc=b[13];
    // Unaccounted trailing sectors may contain metadata outside FAT.
    if(!f->spc||f->spc>DP_SCRATCH/bytes||(f->spc&(f->spc-1))||data>=total||total!=count)return 0;
    f->data=(uint32_t)data;
    uint32_t clusters=(total-f->data)/f->spc;
    if(clusters<65525||clusters>0x0fffffee||root<2||root>clusters+1||
       (uint64_t)size*per<clusters+2||size>0x200000)return 0;
    for(unsigned i=0;i<2;i++){
        uint8_t *s=f->record[i].info;
        if(u32le(s)!=0x41615252||
           u32le(s+484)!=0x61417272||u32le(s+508)!=0xaa550000)return 0;
        uint32_t free_count=u32le(s+488),next=u32le(s+492);
        if((free_count!=UINT32_MAX&&free_count>clusters)||
           (next!=UINT32_MAX&&(next<2||next>clusters+1)))return 0;
    }
    // Never grow into an existing nonzero FAT entry beyond the old end.
    f->capacity=size*per-2;
    if(f->capacity>0x0fffffee)f->capacity=0x0fffffee;
    uint32_t proof=~0u;
    unsigned batch=DP_SCRATCH/2/bytes;
    uint8_t *a=p->scratch,*mirror=a+DP_SCRATCH/2;
    for(unsigned at=0;at<size;){
        unsigned n=size-at<batch?size-at:batch;
        if(!dp_read(io,first+reserved+at,n,a)||
           !dp_read(io,first+reserved+size+at,n,mirror)||!same_bytes(a,mirror,n*bytes))return 0;
        proof=crc_feed(proof,a,n*bytes);
        for(unsigned i=0;i<n*per;i++){
            uint32_t c=at*per+i,v=u32le(a+i*4)&0x0fffffff;
            if(c>=clusters+2){
                if(c-2>=f->capacity)break;
                if(v)f->capacity=c-2;
                continue;
            }
            if(c<2){
                // FAT[1] clean shutdown and previous I/O success are mandatory.
                if(v!=(c?0x0fffffff:0x0ffffff8))return 0;
            }else if(v){
                if(v<2||v==c||(v>clusters+1&&v<0x0ffffff8))return 0;
                f->used++;
                if(c-1>f->highest)f->highest=c-1;
                // Retain every referenced position, even forward references.
                if(v<0x0ffffff8&&v-1>f->highest)f->highest=v-1;
            }else if(c==root)return 0;
        }
        at+=n;
    }
    f->proof=~proof;
    return dp_data_root(p,io,first,f);
}
static uint64_t dp_maximum(const DiskPlan *p,const DiskPart *e,const DiskFat *f){
    uint64_t end=u64le(p->before.primary+48)+1;
    for(unsigned i=0;i<DP_ENTRIES;i++){
        uint64_t first=p->before.part[i].first;
        if(first>e->last&&first<end)end=first;
    }
    uint64_t max=f->data+(uint64_t)f->capacity*f->spc;
    if(max>UINT32_MAX)max=UINT32_MAX;
    return max<end-e->first?max:end-e->first;
}
static void dp_resize(DiskPlan *p){
    DiskFat *f=&p->resized;
    *f=p->original;
    uint32_t clusters=((uint32_t)p->new_count-f->data)/f->spc;
    for(unsigned i=0;i<2;i++){
        dp_put32(f->record[i].boot+32,(uint32_t)p->new_count);
        dp_put32(f->record[i].info+488,clusters-f->used);
        dp_put32(f->record[i].info+492,UINT32_MAX); // No stale allocation hint.
    }
}
