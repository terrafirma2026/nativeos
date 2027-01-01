// A read-only audit owns one USB mount while the SSH future is pending.
// The sole temporary allocation holds the cursor, directory path and a RAM
// copy of the allocation bitmap. Never report orphans after a partial walk.
#include "disk.h"
#include "../core/host.h"
typedef struct {
    uint64_t bytes;
    uint32_t cluster,left,sector,child;
    uint16_t sum,expected;
    uint8_t offset,remaining,stream,subdir,contiguous,dir,end,claimed;
} AuditNode;
typedef struct {
    FATFS *fs;
    unsigned disk,reads,fat_sector,system,files,claimed,removed;
    unsigned bits,sectors,loaded,level,dir_sector,scanned,first,lost,orphans,walked;
    AuditNode path[34]; // Root, up to 32 subdirectories and one data chain.
    uint8_t fat[512],page[512];
    uint64_t map[];
} Audit;
static Audit *audit;
static int auditing(unsigned p){
    return audit&&!audit->removed&&audit->disk+2==p;
}
void ws_audit_cancel(void){
    if(audit){native_release(audit);audit=NULL;}
}
static int audit_read(Audit *a,uint32_t lba,uint8_t *buf){
    return ++a->reads<=65536&&slice_io(a->disk,0,lba,1,buf);
}
static int audit_link(Audit *a,unsigned c,unsigned *next){
    if(c<2||c>=a->fs->n_fatent||c/128>=a->fs->fsize)return 0;
    unsigned s=a->fs->fatbase+c/128;
    if(s!=a->fat_sector){
        if(!audit_read(a,s,a->fat))return 0;
        a->fat_sector=s;
    }
    *next=u32le(a->fat+4*(c%128));
    return 1;
}
static int audit_push(Audit *a,unsigned c,uint64_t bytes,unsigned contiguous,int dir){
    unsigned unit=a->fs->csize*512;
    if(!bytes)return !dir&&!c;
    if(a->level>=33||(dir&&(a->level>=32||bytes%unit))||bytes>(uint64_t)a->bits*unit)return 0;
    a->path[++a->level]=(AuditNode){.cluster=c,.left=(bytes+unit-1)/unit,
        .contiguous=contiguous,.dir=dir};
    return 1;
}
// Consume a single directory entry. Advance the parent's cursor before
// descending. No pointers into the shared sector cache survive the step.
static int audit_entry(Audit *a,AuditNode *f,const uint8_t *p){
    if(++f->offset==16){f->offset=0;f->sector++;}
    if(!f->remaining){
        if(!*p){f->end=1;return 1;}
        if(!(*p&128)||*p==0x83||*p==0xa0)return 1;
        if(*p==0x81||*p==0x82){
            unsigned kind=*p&3;
            uint64_t bytes=u64le(p+24);
            if(a->level||(a->system&kind)||!bytes)return 0;
            if(kind==1&&(p[1]||bytes!=(a->bits+7)/8))return 0;
            a->system|=kind;
            return audit_push(a,u32le(p+20),bytes,0,0);
        }
        if(*p!=0x85||p[1]<2||p[1]>18)return 0;
        f->remaining=1+p[1];f->stream=0;f->subdir=p[4]&16;
        f->expected=u32le(p)>>16;f->sum=0;
    }else if(!f->stream){
        if(p[0]!=0xc0||!(p[1]&1)||!p[3]||f->remaining!=1+(p[3]+14u)/15||
           u64le(p+8)>u64le(p+24))return 0;
        f->child=u32le(p+20);f->bytes=u64le(p+24);f->stream=p[1];
    }else if(*p!=0xc1)return 0;
    for(unsigned b=0;b<32;b++){
        if(*p==0x85&&(b==2||b==3))continue;
        f->sum=(uint16_t)(((f->sum>>1)|(f->sum<<15))+p[b]);
    }
    if(--f->remaining)return 1;
    if(f->sum!=f->expected||!f->stream)return 0;
    a->files++;
    return audit_push(a,f->child,f->bytes,f->stream&2,f->subdir);
}
// At most eight metadata reads or 1024 in-memory steps per executor turn.
static int audit_walk(Audit *a){
    FATFS *v=a->fs;
    unsigned limit=a->reads+8;
    for(unsigned n=0;n<1024&&a->reads<limit;n++){
        AuditNode *f=a->path+a->level;
        unsigned bit=f->cluster-2;
        if(!f->claimed){
            if(bit>=a->bits)return -1;
            uint64_t mask=UINT64_C(1)<<(bit%64);
            if(!(a->map[bit/64]&mask))return -1;
            a->map[bit/64]&=~mask;a->claimed++;f->claimed=1;
        }
        if(f->dir&&!f->end&&f->sector<v->csize){
            unsigned s=v->database+bit*v->csize+f->sector;
            if(s!=a->dir_sector){
                if(!audit_read(a,s,a->page))return -1;
                a->dir_sector=s;
            }
            if(!audit_entry(a,f,a->page+32*f->offset))return -1;
            continue;
        }
        unsigned next=f->cluster+1;
        if(!f->contiguous&&!audit_link(a,f->cluster,&next))return -1;
        if(a->level?!--f->left:next==UINT32_MAX){
            if(f->remaining||(!f->contiguous&&next!=UINT32_MAX))return -1;
            if(!a->level)return a->system==3?1:-1;
            a->level--;
        }else{
            f->cluster=next;f->sector=f->claimed=0;
        }
    }
    return 0;
}
static int audit_begin(unsigned i){
    if(i>=USB_MOUNTS||!usb_ready[i]||media[i].nt||media[i].dirty||media[i].failed||
       volume_busy(i+2))return 0;
    FATFS *v=usb_fs+i;
    if(v->fs_type!=FS_EXFAT||!v->csize||v->n_fatent<3||v->n_fatent>134217730||v->wflag)return 0;
    unsigned bits=v->n_fatent-2,sectors=(bits+4095)/4096;
    Audit *a=native_pages((sizeof(*a)+sectors*512+4095)/4096);
    if(!a)return 0;
    memset(a,0,sizeof(*a));
    a->fs=v;a->disk=i;a->bits=bits;a->sectors=sectors;
    a->fat_sector=a->dir_sector=UINT32_MAX;
    a->path[0]=(AuditNode){.cluster=v->dirbase,.dir=1};
    audit=a;
    return 1;
}
static int audit_turn(Audit *a){
    if(a->loaded<a->sectors){
        unsigned chunk=a->sectors-a->loaded;
        if(chunk>64)chunk=64; // At most eight 4 KiB USB data commands.
        unsigned start=a->loaded*64;
        if(!slice_io(a->disk,0,a->fs->bitbase+a->loaded,chunk,(uint8_t*)(a->map+start)))return -1;
        a->loaded+=chunk;
        if(!a->first)for(unsigned w=start;w<a->loaded*64&&w*64<a->bits;w++){
            uint64_t free=~a->map[w];
            if(!free)continue;
            unsigned bit=w*64+__builtin_ctzll(free);
            if(bit<a->bits)a->first=bit+2;
            break;
        }
        if(a->loaded==a->sectors&&a->bits%64)
            a->map[a->bits/64]&=(UINT64_C(1)<<(a->bits%64))-1;
        return 0;
    }
    if(!a->walked){
        int rc=audit_walk(a);
        if(rc<=0)return rc;
        a->walked=1;
        return 0;
    }
    unsigned words=(a->bits+63)/64,limit=a->scanned+1024;
    if(limit>words)limit=words;
    while(a->scanned<limit){
        unsigned w=a->scanned++;
        uint64_t bits=a->map[w];
        if(!bits)continue;
        if(!a->lost)a->lost=w*64+__builtin_ctzll(bits)+2;
        while(bits){bits&=bits-1;a->orphans++;}
    }
    return a->scanned==words;
}
// -1 failed, 0 needs a fresh foreground turn, 1 complete.
int ws_audit(unsigned i,unsigned *out){
    if(i>=USB_MOUNTS)return -1;
    VOLUME_LIVE(i+2,-1);
    if(!audit&&!audit_begin(i))return -1;
    Audit *a=audit;
    if(a->disk!=i)return -1;
    int rc=a->removed?-1:audit_turn(a);
    if(!rc)return 0;
    unsigned link=0;
    if(rc>0&&a->orphans&&!audit_link(a,a->lost,&link))rc=-1;
    if(rc>0){
        out[0]=a->files;out[1]=a->claimed;out[2]=a->orphans;out[3]=a->lost;out[4]=link;
        out[5]=a->first;out[6]=a->fs->csize*512;
    }
    out[7]=a->reads;
    ws_audit_cancel();
    return rc;
}
