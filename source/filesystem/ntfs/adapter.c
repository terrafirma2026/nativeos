// Native USB backend for libntfs-3g. No host device names, caches, FUSE,
// replay or repair. Include volume.c to run its private log check read-only.
#include "libntfs-3g/volume.c"
#include "api.h"
#include "dir.h"
#include "unistr.h"
#include <linux/fs.h>
extern int slice_io(unsigned,int,uint32_t,unsigned,uint8_t*);
extern int slice_sync(unsigned);
extern void slice_fault(unsigned);
extern int nt_heap(unsigned);
extern void nt_drop(unsigned);
typedef struct {
    unsigned id,rw,mode,broken;
    s64 bytes,cursor,pos;
    ntfs_volume *v;
    ntfs_inode *file;
    ntfs_attr *data;
    MFT_REF dir;
} Mount;
static Mount mounts[8];
typedef struct ntfs_device Dev;
static int dev_open(Dev *d,int flags){
    Mount *m=d->d_private;
    if((flags&O_ACCMODE)==O_RDONLY)NDevSetReadOnly(d);
    else if(!m->rw){errno=EROFS;return -1;}
    NDevSetOpen(d);return 0;
}
static int dev_sync(Dev *d){
    Mount *m=d->d_private;
    if(!slice_sync(m->id)){errno=EIO;return -1;}
    NDevClearDirty(d);return 0;
}
static int dev_close(Dev *d){NDevClearOpen(d);return NDevDirty(d)?dev_sync(d):0;}
static s64 dev_io(Dev *d,void *p,s64 n,s64 off,int wr){
    Mount *m=d->d_private;
    if(off<0||n<0||off>m->bytes||n>m->bytes-off||
       (wr&&(NDevReadOnly(d)||!m->rw))){errno=EIO;return -1;}
    uint8_t buf[512],*a=p;
    for(s64 left=n;left;){
        unsigned s=off/512,k=off%512;
        s64 part;
        if(k||left<512){
            if(!slice_io(m->id,0,s,1,buf))goto fault;
            part=left<512-k?left:512-k;
            if(wr){
                memcpy(buf+k,a,part);
                if(!slice_io(m->id,1,s,1,buf))goto fault;
            }else memcpy(a,buf+k,part);
        }else{
            part=(left/512)*512;
            if(!slice_io(m->id,wr,s,part/512,a))goto fault;
        }
        a+=part;off+=part;left-=part;
    }
    if(wr)NDevSetDirty(d);
    return n;
fault:errno=EIO;return -1;
}
static s64 rd(Dev*d,void*b,s64 n,s64 o){return dev_io(d,b,n,o,0);}
static s64 wr(Dev*d,const void*b,s64 n,s64 o){return dev_io(d,(void*)b,n,o,1);}
static s64 seekdev(Dev*d,s64 off,int how){
    Mount *m=d->d_private;
    s64 v=how==SEEK_SET?0:how==SEEK_CUR?m->cursor:m->bytes;
    if(off< -v||off>m->bytes-v){errno=EINVAL;return -1;}
    return m->cursor=v+off;
}
static s64 readdev(Dev*d,void*b,s64 n){
    Mount *m=d->d_private;
    s64 r=rd(d,b,n,m->cursor);if(r>0)m->cursor+=r;return r;
}
static int ctl(Dev*d,unsigned long code,void *arg){
    Mount *m=d->d_private;
    if(code==BLKGETSIZE64){*(uint64_t*)arg=m->bytes;return 0;}
    if(code==BLKSSZGET){*(int*)arg=512;return 0;}
    if(code==BLKBSZSET&&*(int*)arg==512)return 0;
    errno=ENOTTY;return -1;
}
static struct ntfs_device_operations ops={
    .open=dev_open,.close=dev_close,.seek=seekdev,.read=readdev,
    .pread=rd,.pwrite=wr,.sync=dev_sync,.ioctl=ctl
};
static int mount_volume(Mount *m,int rw){
    Dev *d=ntfs_device_alloc("USB",0,&ops,m);
    if(!d)return 0;
    m->v=ntfs_device_mount(d,rw?NTFS_MNT_NONE:NTFS_MNT_RDONLY);
    if(!m->v){ntfs_device_free(d);return 0;}
    return !ntfs_volume_get_free_space(m->v);
}
int nt_mount(unsigned i,uint32_t sectors,unsigned *rw){
    Mount *m=mounts+i;
    *m=(Mount){.id=i,.bytes=(s64)sectors*512};
    if(!nt_heap(i)||!mount_volume(m,0)){nt_unmount(i);return 0;}
    m->rw=*rw=*rw&&!m->v->flags&&m->v->major_ver==3&&
        !ntfs_volume_check_hiberfile(m->v,0)&&!ntfs_volume_check_logfile(m->v);
    return 1;
}
int nt_unmount(unsigned i){
    Mount *m=mounts+i;
    int ok=!m->broken;
    if(m->v){
        nt_heap(i);
        if(m->file||ntfs_umount(m->v,0))ok=0;
    }
    nt_drop(i);*m=(Mount){0};return ok;
}
int nt_space(unsigned i,uint64_t *total,uint64_t *free_bytes){
    ntfs_volume *v=mounts[i].v;
    if(!v||v->free_clusters<0||v->free_clusters>v->nr_clusters)return 0;
    *total=v->nr_clusters*v->cluster_size;*free_bytes=v->free_clusters*v->cluster_size;
    return 1;
}
static int fault(Mount *m){
    m->broken=1;m->rw=0;slice_fault(m->id);return 4;
}
// Delay the writable mount until an explicit mutation. Mark dirty for the
// operation and clear only after the data, indexes and allocation maps sync.
static int begin(Mount *m){
    if(!m->rw||m->broken||m->file)return 3;
    if(NVolReadOnly(m->v)){
        int rc=ntfs_umount(m->v,0);m->v=NULL;
        if(rc||!mount_volume(m,1)||NVolReadOnly(m->v)||m->v->flags)return fault(m);
    }
    if(ntfs_volume_write_flags(m->v,VOLUME_IS_DIRTY)||!slice_sync(m->id))return fault(m);
    return 0;
}
static int finish(Mount *m,int rc){
    ntfs_volume *v=m->v;
    if(m->broken||rc==4)return fault(m);
    ntfs_inode *meta[]={v->lcnbmp_ni,v->mft_ni,v->mftmirr_ni};
    for(unsigned j=0;j<3;j++)
        if(meta[j]&&NInoDirty(meta[j])&&ntfs_inode_sync(meta[j]))return fault(m);
    if(!slice_sync(m->id)||ntfs_volume_write_flags(v,0)||!slice_sync(m->id))return fault(m);
    return rc;
}
static int isdir(ntfs_inode *n){return !!(n->mrec->flags&MFT_RECORD_IS_DIRECTORY);}
static int allowed(ntfs_inode *n){
    return (n->mft_no>=FILE_first_user||n->mft_no==FILE_root)&&
         !(n->flags&(FILE_ATTR_ENCRYPTED|FILE_ATTR_REPARSE_POINT));
}
static int locked(ntfs_inode *n){
    return n->mft_no!=FILE_root&&(n->flags&(FILE_ATTR_READONLY|FILE_ATTR_SYSTEM|FILE_ATTR_COMPRESSED));
}
typedef struct {
    ntfs_inode *parent,*node;
    ntfschar name[256];
    unsigned len;
} Entry;
static int release(Entry *e,int rc){
    if(e->node&&ntfs_inode_close(e->node))rc=4;
    if(e->parent&&ntfs_inode_close(e->parent))rc=4;
    e->node=e->parent=NULL;
    return rc;
}
// The caller validates absolute ASCII paths. Walk the index one component
// at a time. Never descend into a reparse point or expose named streams.
static int lookup(Mount *m,const char *p,Entry *e){
    e->node=ntfs_inode_open(m->v,FILE_root);
    if(!e->node)return 4;
    while(*p){
        while(*p=='/')p++;
        if(!*p)break;
        if(!isdir(e->node))return 2;
        if(e->parent&&ntfs_inode_close(e->parent)){e->parent=NULL;return 4;}
        e->parent=e->node;e->node=NULL;e->len=0;
        while(*p&&*p!='/'){
            if(e->len>=255)return 3;
            e->name[e->len++]=*p++;
        }
        if(ntfs_forbidden_names(m->v,e->name,e->len,1))return 3;
        NVolClearCaseSensitive(m->v);
        MFT_REF r=ntfs_inode_lookup_by_name(e->parent,e->name,e->len);
        NVolSetCaseSensitive(m->v);
        if(r==(MFT_REF)-1)return errno==ENOENT?(*p?2:1):4;
        if(MREF(r)<FILE_first_user)return 3;
        e->node=ntfs_inode_open(m->v,r);
        if(!e->node)return 4;
        if(!allowed(e->node))return 3;
    }
    return 0;
}
static void attrs(ntfs_inode *n,uint64_t size,unsigned *a){
    a[0]=size;a[2]=size>>32;
    a[1]=isdir(n)?0040755:0100644;
    if(locked(n))a[1]&=~0222u;
}
int nt_stat(unsigned i,const char *path,unsigned *a){
    Mount *m=mounts+i;
    if(!m->v||m->broken)return 4;
    if(!path){
        attrs(m->file,m->data->data_size,a);return 0;
    }
    nt_heap(i);
    Entry e={0};int rc=lookup(m,path,&e);
    if(!rc)attrs(e.node,isdir(e.node)?0:e.node->data_size,a);
    return release(&e,rc==1?2:rc);
}
static int create(Entry *e,int dir){
    if(!e->parent||locked(e->parent))return 3;
    e->node=ntfs_create(e->parent,0,e->name,e->len,dir?S_IFDIR:S_IFREG);
    if(!e->node)return 4;
    ntfs_inode_update_times(e->parent,NTFS_UPDATE_MCTIME);
    int rc=ntfs_inode_close_in_dir(e->node,e->parent);
    e->node=NULL;
    return rc?4:0;
}
int nt_open(unsigned i,const char *p,unsigned flags){
    Mount *m=mounts+i;
    int write=!!(flags&2),rc;
    if(m->broken||!m->v)return 4;
    nt_heap(i);
    if(write&&(rc=begin(m)))return rc;
    Entry e={0};
    rc=lookup(m,p,&e);
    if(flags==64){
        if(!rc&&!isdir(e.node))rc=2;
        if(!rc){m->dir=e.node->mft_no;m->pos=0;}
        return release(&e,rc==1?2:rc);
    }
    if(rc==1&&(flags&8)){
        rc=create(&e,0);
        rc=release(&e,rc);
        if(!rc)rc=lookup(m,p,&e);
    }else if(!rc&&(flags&32))rc=3;
    if(rc==1)rc=2;
    if(!rc&&(isdir(e.node)||(write&&locked(e.node))))rc=3;
    if(!rc){
        m->data=ntfs_attr_open(e.node,AT_DATA,AT_UNNAMED,0);
        if(!m->data)rc=4;
        else if((flags&16)&&ntfs_attr_truncate(m->data,0))rc=4;
    }
    if(!rc){m->file=e.node;e.node=NULL;m->mode=flags;}
    else if(m->data){ntfs_attr_close(m->data);m->data=NULL;}
    rc=release(&e,rc);
    return write&&rc?finish(m,rc):rc;
}
int nt_io(unsigned i,int write,uint64_t pos,uint8_t *b,unsigned remaining,unsigned n,unsigned *done){
    Mount *m=mounts+i;
    nt_heap(i);
    if(!m->data||m->broken)return 4;
    uint64_t len=m->data->data_size;
    if(write&&(m->mode&4))pos=len;
    if(!write&&pos>=len)return 1;
    if(n>remaining||pos>len||pos>(uint64_t)INT64_MAX-remaining)return 4;
    if(!n)return 0;
    s64 r=write?ntfs_attr_pwrite(m->data,pos,n,b):ntfs_attr_pread(m->data,pos,n,b);
    if(r<0||(write&&r!=n))return write?fault(m):4;
    *done=r;return 0;
}
int nt_close(unsigned i,int directory){
    Mount *m=mounts+i;
    if(directory){m->dir=0;return 0;}
    nt_heap(i);
    int wr=!!(m->mode&2);
    if(wr)ntfs_inode_update_times(m->file,NTFS_UPDATE_MCTIME);
    ntfs_attr_close(m->data);m->data=NULL;
    int rc=ntfs_inode_close(m->file)?4:0;
    m->file=NULL;
    return wr?finish(m,rc):rc;
}
// libntfs sets pos to the current record before invoking fill. Stop on
// one candidate or eight cheap skips, then resume just past that record.
enum { SKIP_LIMIT=8 };
typedef struct {char *name;MFT_REF ref;unsigned skipped;} Listing;
static int fill(void *arg,const ntfschar *s,int len,int type,s64 pos,MFT_REF ref,unsigned dt){
    (void)pos;(void)dt;
    Listing *l=arg;
    if(type==FILE_NAME_DOS||MREF(ref)<FILE_first_user||len<=0||len>255||
        (len<=2&&s[0]=='.'&&(len==1||s[1]=='.')))goto skip;
    for(int k=0;k<len;k++){
        if(s[k]<32||s[k]>126)goto skip;
        l->name[k]=s[k];
    }
    l->name[len]=0;l->ref=ref;return 1;
skip:
    return ++l->skipped==SKIP_LIMIT;
}
int nt_cursor(unsigned i,NtCursor *c,int save){
    Mount *m=mounts+i;
    if(!m->dir||m->broken)return 0;
    if(save)*c=(NtCursor){m->dir,m->pos};
    else{
        if(c->dir!=m->dir||c->pos<0)return 0;
        m->pos=c->pos;
    }
    return 1;
}
int nt_next(unsigned i,char *name,unsigned *a){
    Mount *m=mounts+i;
    nt_heap(i);
    if(!m->dir||m->broken)return 4;
    ntfs_inode *d=ntfs_inode_open(m->v,m->dir);
    if(!d)return 4;
    Listing l={.name=name};
    s64 start=m->pos;
    int rc=ntfs_readdir(d,&m->pos,&l,fill);
    if(ntfs_inode_close(d))return 4;
    if(!l.ref&&l.skipped<SKIP_LIMIT)return rc?4:1;
    if(m->pos<start||m->pos==INT64_MAX)return 4;
    m->pos++;
    if(!l.ref)return 9;
    ntfs_inode *n=ntfs_inode_open(m->v,l.ref);
    if(!n)return 4;
    int show=allowed(n);
    if(show)attrs(n,isdir(n)?0:n->data_size,a);
    if(ntfs_inode_close(n))return 4;
    return show?0:9;
}
static int change(Mount *m,unsigned op,const char *p,const char *to){
    Entry e={0};
    int rc=lookup(m,p,&e);
    if(op==14)return release(&e,rc==1?create(&e,1):rc?rc:3);
    if(rc)return release(&e,rc==1?2:rc);
    if(!e.parent||locked(e.node)||locked(e.parent)||m->dir==e.node->mft_no||
       (op==15&&!isdir(e.node))||(op==13&&isdir(e.node)))return release(&e,3);
    if(op==18){
        // Link the new name first. Never replace a target or move a directory.
        if(isdir(e.node))return release(&e,3);
        Entry dest={0};
        rc=lookup(m,to,&dest);
        if(rc!=1||locked(dest.parent))return release(&e,release(&dest,rc==4?4:3));
        rc=ntfs_link(e.node,dest.parent,dest.name,dest.len);
        if(!rc)ntfs_inode_update_times(dest.parent,NTFS_UPDATE_MCTIME);
        rc=release(&dest,rc?4:0);
        rc=release(&e,rc);
        if(rc)return rc;
        if(lookup(m,p,&e))return release(&e,4);
    }else if(op!=13&&op!=15)return release(&e,8);
    if(ntfs_delete(m->v,NULL,e.node,e.parent,e.name,e.len))
        return errno==ENOTEMPTY?3:4;
    return 0;
}
int nt_change(unsigned i,unsigned op,const char *p,const char *to){
    Mount *m=mounts+i;
    nt_heap(i);
    int rc=begin(m);
    if(rc)return rc;
    return finish(m,change(m,op,p,to));
}
