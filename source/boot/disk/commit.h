// No installer writes are possible until a caller has reviewed a complete
// DiskPlan and explicitly requested disk_apply(). The driver must reject a
// changed media ID on every read, write and flush, including during undo.
static int dp_blank(DiskPlan *p,const DiskIO *io){
    unsigned batch=DP_SCRATCH/io->bytes;
    for(uint64_t at=0;at<io->blocks;){
        unsigned n=io->blocks-at<batch?(unsigned)(io->blocks-at):batch;
        if(!dp_read(io,at,n,p->scratch)||!dp_zero(p->scratch,n*io->bytes))return 0;
        at+=n;
    }
    return 1;
}
static int dp_verify(DiskPlan *p,const DiskIO *io,int saved){
    if(!dp_map(p,io,NULL,saved?&p->after:&p->before))return 0;
    if(!p->resize)return 1;
    DiskFat f;
    return dp_fat(p,io,p->old_first,saved?p->new_count:p->old_count,&f)&&
        same_bytes((const uint8_t *)&f,(const uint8_t *)(saved?&p->resized:&p->original),sizeof f);
}
static void dp_init(DiskPlan *p,const uint8_t disk_guid[16]){
    DiskMap *m=&p->after;
    unsigned tail=dp_table(p->bytes)+1;
    uint8_t *a=m->mbr+446;
    a[2]=2;a[4]=0xee;a[5]=a[6]=a[7]=255; // Protective MBR, start CHS 0:0:2.
    dp_put32(a+8,1);
    dp_put32(a+12,p->blocks-1>UINT32_MAX?UINT32_MAX:(uint32_t)(p->blocks-1));
    m->mbr[510]=0x55;m->mbr[511]=0xaa;
    for(unsigned i=0;i<2;i++){
        uint8_t *h=i?m->backup:m->primary;
        __builtin_memcpy(h,"EFI PART",8);
        dp_put32(h+8,0x10000);dp_put32(h+12,92);
        dp_put64(h+24,i?p->blocks-1:1);dp_put64(h+32,i?1:p->blocks-1);
        dp_put64(h+40,tail+1);dp_put64(h+48,p->blocks-tail-1);
        __builtin_memcpy(h+56,disk_guid,16);
        dp_put64(h+72,i?p->blocks-tail:2);
        dp_put32(h+80,DP_ENTRIES);dp_put32(h+84,128);
    }
}
static const char *dp_finish(DiskPlan *p){
    if(p->dos){
        for(unsigned i=0;i<4;i++){
            DiskPart *e=p->after.part+i;
            uint8_t *r=p->after.mbr+446+16*i;
            if(!e->first){__builtin_memset(r,0,16);continue;}
            if(!r[4]){
                r[4]=0xef;
                r[1]=254;r[2]=r[3]=255;
                dp_put32(r+8,e->first);
            }else if(e->last==p->before.part[i].last)continue;
            r[5]=254;r[6]=r[7]=255;
            dp_put32(r+12,e->last-e->first+1);
        }
        if(!mbr_valid(p->after.mbr,p->blocks))return "Invalid proposed MBR.";
        p->seal=dp_seal(p);p->phase=DP_SELECTED;
        return NULL;
    }
    uint32_t crc=dp_crc(p->after.entries,sizeof p->after.entries);
    for(unsigned i=0;i<2;i++){
        uint8_t *h=i?p->after.backup:p->after.primary;
        dp_put32(h+88,crc);dp_put32(h+16,gpt_checksum(h,92));
    }
    if(!dp_check_headers(&p->after,p->blocks,p->bytes))return "Invalid proposed GPT.";
    p->seal=dp_seal(p);p->phase=DP_SELECTED;
    return NULL;
}

// Every new choice invalidates the previous approval, including failures.
static int dp_current(DiskPlan *p,const DiskIO *io){
    if(p&&p->phase==DP_SELECTED)p->phase=DP_SCANNED;
    return p&&io&&io->read&&p->bytes==io->bytes&&p->blocks==io->blocks&&
           p->phase==DP_SCANNED&&p->seal==dp_seal(p)&&dp_map(p,io,NULL,&p->before);
}
// Both standalone edits and install-in-tail use the same verified FAT plan.
static int dp_size(DiskPlan *p,const DiskIO *io,unsigned index,uint64_t keep,const DiskGap *gap){
    const DiskPart *old=p->before.part+index;
    uint64_t count=old->last-old->first+1;
    DiskFat f;
    if(keep==count||old->attributes||!same_bytes(old->type,dp_data,16)||
       !dp_fat(p,io,old->first,count,&f)||(gap&&dp_crc(&f,sizeof f)!=gap->proof)||
       keep<dp_minimum(&f,p->bytes)||keep>dp_maximum(p,old,&f))return 0;
    p->original=f;p->resize=index+1;
    p->old_first=old->first;p->old_count=count;p->new_count=keep;
    dp_resize(p);
    return 1;
}
static void dp_propose(DiskPlan *p){
    p->after=p->before;
    if(p->resize)p->after.part[p->resize-1].last=p->old_first+p->new_count-1;
}
static const char *disk_edit(DiskPlan *p,const DiskIO *io,unsigned index,uint64_t keep){
    if(!dp_current(p,io)||p->blank||index>=DP_ENTRIES)return "Disk changed. Refresh and select again.";
    const DiskPart *old=p->before.part+index;
    if(dp_zero(old->type,16)||old->attributes)return "Missing or protected partition.";
    if(keep&&!dp_size(p,io,index,keep,NULL))return "Size exceeds the verified FAT32 range.";
    if(!keep)p->resize=0;
    dp_propose(p);
    if(!keep)p->after.part[index]=(DiskPart){0};
    return dp_finish(p);
}
static const char *disk_select(DiskPlan *p,const DiskIO *io,unsigned index,uint64_t sectors,
                               const uint8_t guid[16],const uint8_t disk_guid[16]){
    if(!dp_current(p,io))return "Disk changed. Refresh and select again.";
    if(index>=p->slots||sectors<disk_min(p->bytes)||sectors>p->slot[index].count||sectors%disk_mib(p->bytes))
        return "Select a whole MiB within the displayed range.";
    const DiskGap *gap=p->slot+index;
    const uint8_t *id=p->blank?disk_guid:p->before.primary+56;
    if(!id||!guid||dp_zero(id,16)||dp_zero(guid,16)||same_bytes(id,guid,16))
        return "Invalid disk or partition ID.";
    for(unsigned i=0;i<DP_ENTRIES;i++)
        if(same_bytes(p->before.part[i].guid,guid,16))return "Duplicate partition ID.";
    if(p->blank&&!dp_blank(p,io))return "Disk is unreadable or contains data. No changes made.";
    uint64_t start=gap->first;
    if(gap->shrink){
        const DiskPart *old=p->before.part+gap->shrink-1;
        start=dp_down(old->last+1,disk_mib(p->bytes))-sectors;
        if(!dp_size(p,io,gap->shrink-1,start-old->first,gap))
            return "FAT32 allocation changed. Refresh and select again.";
    }else p->resize=0;
    p->first=start;p->count=sectors;
    __builtin_memcpy(p->guid,guid,16);
    dp_propose(p);
    if(p->blank)dp_init(p,id);
    DiskPart *e=&p->after.part[p->part-1];
    *e=(DiskPart){.first=start,.last=start+sectors-1,.name=u"NativeOS"};
    __builtin_memcpy(e->type,dp_esp,16);
    __builtin_memcpy(e->guid,guid,16);
    return dp_finish(p);
}

typedef struct {uint64_t lba;unsigned n;const uint8_t *before,*after;} DiskEdit;
static unsigned dp_edits(DiskPlan *p,DiskEdit *edits){
    // Grow the partition before its filesystem. Shrink in the reverse order.
    unsigned grow=p->resize&&p->new_count>p->old_count;
    unsigned n=grow?(p->dos?1:4):0;
    const DiskFat *o=&p->original,*v=&p->resized;
    if(p->resize){
        for(unsigned j=0;j<2;j++){
            unsigned i=1-j;
            uint64_t base=p->old_first+6*i;
            edits[n++]=(DiskEdit){base+1,1,o->record[i].info,v->record[i].info};
            edits[n++]=(DiskEdit){base,1,o->record[i].boot,v->record[i].boot};
        }
    }
    if(grow)n=0;
    // UEFI §5.3.2. Write and verify the backup before touching the primary.
    unsigned table=dp_table(p->bytes);
    const DiskMap *a=&p->before,*b=&p->after;
    if(p->dos){
        edits[n++]=(DiskEdit){0,1,a->mbr,b->mbr};
        return grow?5:n;
    }
    for(unsigned j=0;j<2;j++){
        unsigned i=1-j;
        edits[n++]=(DiskEdit){i?p->blocks-table-1:2,table,a->entries,b->entries};
        edits[n++]=(DiskEdit){i?p->blocks-1:1,1,i?a->backup:a->primary,i?b->backup:b->primary};
    }
    if(p->blank)edits[n++]=(DiskEdit){0,1,a->mbr,b->mbr};
    return grow?8:n;
}
static int dp_write(DiskPlan *p,const DiskIO *io,const DiskEdit *x,const uint8_t *data){
    return io->write(io->ctx,x->lba,x->n,data)&&io->flush(io->ctx)&&
           dp_same(p,io,x->lba,x->n,data);
}
static int dp_revert(DiskPlan *p,const DiskIO *io,const DiskEdit *x){
    if(!dp_read(io,x->lba,x->n,p->scratch))return 0;
    if(same_bytes(p->scratch,x->before,x->n*io->bytes))return 1;
    // A partial multi-sector write is recoverable. A torn sector or a
    // change by another writer needs inspection, never overwrite it here.
    for(unsigned i=0;i<x->n*io->bytes;i+=io->bytes)
        if(!same_bytes(p->scratch+i,x->before+i,io->bytes)&&
           !same_bytes(p->scratch+i,x->after+i,io->bytes))return 0;
    return dp_write(p,io,x,x->before);
}
static int dp_undo(DiskPlan *p,const DiskIO *io,const DiskEdit *edits,unsigned n,int saved){
    if(saved&&!p->dos){
        // Undo the two groups in reverse order, backup before primary
        // within each group. A new blank disk has an extra MBR edit.
        unsigned map=n-4-p->blank;
        for(unsigned i=map;i<n;i++)if(!dp_revert(p,io,edits+i))return 0;
        for(unsigned i=0;i<map;i++)if(!dp_revert(p,io,edits+i))return 0;
    }else{
        // Undo an interrupted save from the damaged copy backwards. Keep
        // the intact copy available until the other one is back in place.
        while(n)if(!dp_revert(p,io,edits+--n))return 0;
    }
    return io->flush(io->ctx)&&dp_verify(p,io,0);
}
static const char *dp_commit(DiskPlan *p,const DiskIO *io,int restore){
    if(!p||!io||!io->read||!io->write||!io->flush||io->blocks!=p->blocks||io->bytes!=p->bytes||
       p->phase!=(restore?DP_SAVED:DP_SELECTED)||p->seal!=dp_seal(p))
        return restore?"Cannot restore this disk plan. Inspect disk before retrying.":
                       "No matching disk plan. Refresh before saving.";
    p->phase=DP_STOPPED;
    if(!io->flush(io->ctx)||!dp_verify(p,io,restore)||(!restore&&p->blank&&!dp_blank(p,io)))
        return restore?"Disk changed. Metadata not restored. Inspect disk before retrying.":
                       "Disk changed or unavailable. No writes attempted.";
    DiskEdit edits[9];
    unsigned n=dp_edits(p,edits),touched=0;
    if(!restore){
        while(touched<n){
            const DiskEdit *x=edits+touched;
            if(!dp_same(p,io,x->lba,x->n,x->before))break;
            touched++;
            if(!dp_write(p,io,x,x->after))goto failed;
        }
        if(touched==n&&dp_verify(p,io,1)){
            p->phase=DP_SAVED;
            return NULL;
        }
    }
failed:
    if(dp_undo(p,io,edits,restore?n:touched,restore))
        return restore?NULL:"Save failed. Original partition metadata restored.";
    return "Disk state uncertain. Stop and inspect the disk before retrying.";
}
static const char *disk_apply(DiskPlan *p,const DiskIO *io){return dp_commit(p,io,0);}
static inline const char *disk_restore(DiskPlan *p,const DiskIO *io){return dp_commit(p,io,1);}
