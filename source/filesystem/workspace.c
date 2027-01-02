// Each volume has one active filesystem call. Independent volumes may
// progress on other stacks. libntfs also owns one global allocator context.
#include <stdint.h>
#include <string.h>
#include "fatfs/ff.h"
#include "disk.h"
#include "blob.h"
#include "../core/host.h"
#include "fatfs/diskio.h"
extern int lab_blocks(int,uint32_t,unsigned,uint8_t*);
extern int esp_blocks(int,uint32_t,unsigned,uint8_t*);
extern int usb_blocks(unsigned,uint32_t,unsigned,uint8_t*);
enum { USB_MOUNTS=FF_VOLUMES-2 };
static unsigned usb_present[USB_MOUNTS],usb_ready[USB_MOUNTS];
#include "usb_volume.h"
#include "ntfs/api.h"
void slice_fault(unsigned i){slice_fail(media+i);}
static const char volume_name[FF_VOLUMES][11]={
    "/workspace","/efi","/usb","/usb2","/usb3","/usb4","/usb5","/usb6","/usb7","/usb8"
};
#ifdef NATIVE_PORTABLE
extern unsigned workspace_sector_size(void);
#endif
DSTATUS disk_initialize(BYTE p){
    if(p>=2&&p<FF_VOLUMES)return usb_present[p-2]?(media[p-2].rw?0:STA_PROTECT):STA_NOINIT;
    return p>1?STA_NOINIT:0;
}
DSTATUS disk_status(BYTE p){return disk_initialize(p);}
DRESULT disk_ioctl(BYTE p,BYTE cmd,void *b){
    if(cmd==GET_SECTOR_SIZE&&p<FF_VOLUMES){
        unsigned bytes=512; // RAM and USB use their own 512-byte block interface.
#ifdef NATIVE_PORTABLE
        if(!p)bytes=workspace_sector_size();
#endif
        if(!disk_sector_ok(bytes))return RES_PARERR;
        *(WORD *)b=bytes;
        return RES_OK;
    }
    (void)b;
#ifdef NATIVE_ARM64
    extern int workspace_sync(void);
    if(!p&&cmd==CTRL_SYNC)return workspace_sync()?RES_OK:RES_ERROR;
#endif
    if(p>=2&&p<FF_VOLUMES&&cmd==CTRL_SYNC)return slice_sync(p-2)?RES_OK:RES_ERROR;
    return p<=1&&cmd==CTRL_SYNC?RES_OK:RES_PARERR; // synchronous FUA writes
}
static DRESULT disk_io(BYTE p,int write,BYTE *b,LBA_t s,UINT n){
    if(p<2)return (p?esp_blocks(write,s,n,b):lab_blocks(write,s,n,b))?RES_OK:RES_ERROR;
    if(write&&(p>=FF_VOLUMES||!usb_writable(p-2)||media[p-2].nt))return RES_WRPRT;
    return slice_io(p-2,write,s,n,b)?RES_OK:RES_ERROR;
}
DRESULT disk_read(BYTE p,BYTE *b,LBA_t s,UINT n){
    return disk_io(p,0,b,s,n);
}
DRESULT disk_write(BYTE p,const BYTE *b,LBA_t s,UINT n){
    return disk_io(p,1,(BYTE*)b,s,n);
}
// ASCII subset of the code page, including long names.
WCHAR ff_oem2uni(WCHAR c,WORD cp){(void)cp;return c<128?c:0;}
WCHAR ff_uni2oem(DWORD c,WORD cp){(void)cp;return c<128?c:0;}
DWORD ff_wtoupper(DWORD c){return c>='a'&&c<='z'?c-32:c;}
static FATFS fs,efi_fs,usb_fs[USB_MOUNTS];
static int readonly(unsigned p){return p>=2&&!usb_writable(p-2);}
static int is_nt(unsigned p){
#ifdef NATIVE_FAT_ONLY
    (void)p;return 0;
#else
    return p>=2&&media[p-2].nt;
#endif
}
#include "ownership.h"
_Static_assert(FF_FS_LOCK>=4,"FatFs must lock both clients' file and directory handles");
typedef struct {
    FIL file;
    DIR dir;
    unsigned fh,dh,fp,dp,access_mode,rootdir,root_index;
} Client;
static Client desktop,remote;
static unsigned changes[FF_VOLUMES];
static unsigned char *workspace_notice;
void ws_watch(unsigned char *notice){workspace_notice=notice;}
static void volume_changed(unsigned p){
    changes[p]++;
    if(!p&&workspace_notice)*workspace_notice=1;
}
unsigned ws_revision(unsigned vol){return vol<FF_VOLUMES?changes[vol]:0;}
static unsigned ready,efi_ready,serial;
static int mounted(unsigned p){return p>=2?usb_ready[p-2]:p?efi_ready:ready;}
static int using_volume(const Client *u,unsigned p){
    return (u->fh&&u->fp==p)||(u->dh&&!u->rootdir&&u->dp==p);
}
static int volume_busy(unsigned p){
    return using_volume(&desktop,p)||using_volume(&remote,p);
}
static void invalidate(Client *u,unsigned p){
    if(u->fh&&u->fp==p)u->fh=0;
    if(u->dh&&!u->rootdir&&u->dp==p)u->dh=0;
}
#include "exfat_check.h"
static unsigned next(void){if(!++serial)serial++;return serial;}
static int code(FRESULT r){
    switch(r){
    case FR_OK:return 0;
    case FR_NO_FILE:case FR_NO_PATH:return 2;
    case FR_DENIED:case FR_INVALID_NAME:case FR_WRITE_PROTECTED:return 3;
    default:return 4;
    }
}
#ifdef NATIVE_PORTABLE
extern int portable_live(void);
extern unsigned portable_seed(const uint8_t **);
#endif
int ws_mount(void){
    FILINFO f;
#ifdef NATIVE_PORTABLE
    // Only a dedicated, revalidated installation volume or the RAM disk
    // can reach this path. Never expose a second /efi alias.
    int live=portable_live();
    ready=efi_ready=0;
    if(f_mount(&fs,"",1)!=FR_OK||fs.volbase||
       fs.fs_type!=(live?FS_FAT16:FS_FAT32))return 0;
    if(live){
        if(f_mkdir("/workspace")!=FR_OK)return 0;
        const uint8_t *catalogue;
        unsigned n=portable_seed(&catalogue);
        if(n){
            FIL seed;
            UINT written=0;
            if(f_open(&seed,"/workspace/native.cat",FA_CREATE_NEW|FA_WRITE)!=FR_OK)return 0;
            FRESULT result=f_write(&seed,catalogue,n,&written);
            if(f_close(&seed)!=FR_OK||result!=FR_OK||written!=n)return 0;
        }
    }
    ready=f_stat("/workspace",&f)==FR_OK&&(f.fattrib&AM_DIR);
#else
    char label[16]={0};
    ready=f_mount(&fs,"",1)==FR_OK && fs.fs_type==FS_FAT32 && !fs.volbase &&
        fs.csize==32 && f_getlabel("",label,0)==FR_OK &&
        !memcmp(label,"LABDATA",8) && f_stat("/workspace",&f)==FR_OK && (f.fattrib&AM_DIR);
    efi_ready=f_mount(&efi_fs,"1:",1)==FR_OK && efi_fs.fs_type==FS_FAT32 &&
        !efi_fs.volbase && f_stat("1:/EFI/OptiPlexLab/Native.efi",&f)==FR_OK;
#endif
    if(ready)space_prime(0);
    if(efi_ready)space_prime(1);
    return ready;
}
// Under the volume lock, invalidate handles before another disk can reuse this path.
static void usb_detach(unsigned i){
    mount_generation[i+2]++;
    snapshot[i+2]=(SpaceSnapshot){0};
    if(usb_present[i])volume_changed(i+2);
    if(auditing(i+2))audit->removed=1;
    invalidate(&desktop,i+2);
    invalidate(&remote,i+2);
    usb_present[i]=usb_ready[i]=0;
    char drive[]={'2'+i,':',0};
    if(is_nt(i+2)){
        HOLD_MUTEX(allocator,&nt_context);
        nt_unmount(i);
    }else f_mount(NULL,drive,0);
    media[i]=(Slice){0};
}
void ws_usb_remove(unsigned i){
    if(i>=USB_MOUNTS)return;
    HOLD_MUTEX(window,volume_gate+i+2);
    usb_detach(i);
}
static int usb_attach(unsigned i){
    usb_present[i]=1;
    if(!slice_find(i))return 0;
#ifdef NATIVE_PORTABLE
    if(portable_live())media[i].rw=0;
#endif
    if(is_nt(i+2)){
        HOLD_MUTEX(allocator,&nt_context);
        return nt_mount(i,media[i].count,&media[i].rw);
    }
    char drive[]={'2'+i,':',0};
    return f_mount(usb_fs+i,drive,1)==FR_OK&&!usb_fs[i].volbase;
}
int ws_usb_mount(unsigned i){
    if(i>=USB_MOUNTS)return 0;
    HOLD_MUTEX(window,volume_gate+i+2);
    usb_detach(i);
    usb_ready[i]=usb_attach(i);
    if(!usb_ready[i])usb_detach(i);
    else space_prime(i+2);
    return usb_ready[i];
}
int ws_usb_eject(unsigned i){
    if(i>=USB_MOUNTS)return 0;
    VOLUME_LIVE(i+2,0);
    if(!usb_ready[i]||volume_busy(i+2)||auditing(i+2))return 0;
    if(!slice_sync(i))return 0;
    if(is_nt(i+2)){
        int ok=nt_unmount(i);
        media[i].nt=0;
        if(!ok||!slice_sync(i)){usb_ready[i]=0;return 0;}
    }
    usb_detach(i);
    return 1;
}
#include "driver_files.h"
int ws_ready(void){return ready;}
// Local callers check their own slots. Shutdown must check both.
int ws_idle(void){return !desktop.fh&&!desktop.dh;}
int ws_all_idle(void){
    for(unsigned i=0;i<FF_VOLUMES;i++)if(volume_gate[i].holder)return 0;
    return ws_idle()&&!remote.fh&&!remote.dh&&!audit;
}
static int close_handle(Client *u,unsigned h){
    if(!h)return 4;
    unsigned volume=h==u->dh?u->dp:u->fp;
    if(h==u->dh&&u->rootdir){u->dh=u->rootdir=0;return 0;}
    if(h!=u->dh&&h!=u->fh)return 4;
    VOLUME_LIVE(volume,4);
    if(h==u->dh){
        u->dh=0;
        return is_nt(u->dp)?nt_close(u->dp-2,1):code(f_closedir(&u->dir));
    }
    if(h!=u->fh)return 4;
    u->fh=0;
    unsigned p=u->fp;
    if(u->access_mode&2)volume_changed(p);
    if(is_nt(p))return nt_close(p-2,0);
    int r=code(f_close(&u->file));
    if(p>=2&&(!slice_sync(p-2)||r))return 4;
    return r;
}
int ws_close(unsigned h){return close_handle(&desktop,h);}
int ws_remote_close(unsigned h){return close_handle(&remote,h);}
static void end_handles(Client *u){
    if(u->fh)close_handle(u,u->fh);
    if(u->dh)close_handle(u,u->dh);
}
int ws_remote_active(void){return remote.fh||remote.dh||audit;}
void ws_remote_end(void){ws_audit_cancel();end_handles(&remote);}
void ws_end(void){end_handles(&desktop);ws_remote_end();}
// Match the complete first component. Only /workspace retains its name
// on disk. Missing roots have distinct stat errors from invalid paths.
static int resolve(const char *s,char *dst){
    if(!s||s[0]!='/')return 3;
    unsigned first=0,start=1;
    for(unsigned i=1;;i++){
        if(i==512)return 3;
        unsigned c=(unsigned char)s[i];
        if(c&&c!='/'){
            if(c<32||c>126||c==':'||c=='\\')return 3;
            continue;
        }
        if(!first)first=i;
        if(s[start]=='.'&&(i==start+1||(i==start+2&&s[start+1]=='.')))return 3;
        if(!c)break;
        start=i+1;
    }
    if(first>=sizeof *volume_name)return 3;
    for(unsigned p=0;p<FF_VOLUMES;p++){
        if(volume_name[p][first]||memcmp(s,volume_name[p],first))continue;
        if(!mounted(p))return s[first]?3:p>=2?2:4;
        dst[0]='0'+p;dst[1]=':';
        strcpy(dst+2,p==0?s:s[first]?s+first:"/");
        return 0;
    }
    return 3;
}
static int open_handle(Client *u,const char *s,unsigned flags,unsigned *out){
    char path[520];
    if(!s)return 3;
    if(!strcmp(s,"/")){
        if(flags!=64||u->dh)return 3;
        u->rootdir=1;u->root_index=0;*out=u->dh=next();return 0;
    }
    if(resolve(s,path))return 3;
    unsigned p=path[0]-'0';
    VOLUME_LIVE(p,4);
    if(readonly(p)&&flags!=64&&flags!=1)return 3;
    if(auditing(p))return 4;
    // libntfs keeps one file and directory cursor per volume. FatFs
    // provides its own object locks including aliases and case variants.
    if(is_nt(p)&&using_volume(u==&desktop?&remote:&desktop,p))return 4;
    int dir=flags==64;
    if(dir?u->dh:u->fh||!strcmp(s,volume_name[p]))return 4;
    if(!dir&&(!(flags&3)||flags&~63||((flags&60)&&!(flags&2))||
       ((flags&32)&&!(flags&8))))return 8;
    int r;
    if(is_nt(p))r=nt_open(p-2,path+2,flags);
    else if(dir)r=code(f_opendir(&u->dir,path));
    else{
        BYTE mode=flags&3;
        if(flags&32)mode|=FA_CREATE_NEW;
        else if(flags&8)mode|=(flags&16)?FA_CREATE_ALWAYS:FA_OPEN_ALWAYS;
        r=code(f_open(&u->file,path,mode));
        if(!r&&(flags&16)&&!(flags&8)){
            r=code(f_truncate(&u->file));
            if(r)f_close(&u->file);
        }
    }
    if(r)return r;
    *out=next();
    if(dir){u->dp=p;u->dh=*out;}
    else{u->fp=p;u->fh=*out;u->access_mode=flags;}
    return 0;
}
// Keep the final document check, staging and rename in one transaction.
void ws_save_begin(void){FS_LOCK(volume_gate);}
void ws_save_end(void){FS_UNLOCK(volume_gate);}
int ws_open(const char *s,unsigned flags,unsigned *out){return open_handle(&desktop,s,flags,out);}
int ws_remote_open(const char *s,unsigned flags,unsigned *out){return open_handle(&remote,s,flags,out);}
// An open read-only FAT32 file has a stable chain under FF_FS_LOCK.
// Give each reader its own FAT sector window when the volume is clean.
// Only seek/read use the private view. Close and metadata still use the
// mounted volume. A nested Notepad commit keeps its outer lock.
_Static_assert(!FF_FS_TINY&&FF_FS_LOCK>=5,"independent read windows require file locks");
static int file_bytes(Client *u,int write,uint64_t pos,uint8_t *b,unsigned n,unsigned part,unsigned *done){
    if(write&&(u->access_mode&4))pos=f_size(&u->file);
    if(!write && pos>=f_size(&u->file))return 1;
    // No sparse writes or exposure of uninitialized clusters.
    if(pos>f_size(&u->file)||n>UINT64_MAX-pos||(write&&u->file.obj.fs->fs_type!=FS_EXFAT&&(pos>UINT32_MAX||n>UINT32_MAX-pos)))return 4;
    if(pos!=f_tell(&u->file)){
        uint64_t target=pos;
        if(u==&remote){
            // FatFs follows links from the current cluster on a forward seek,
            // or the first cluster after a rewind. End partial seeks at a
            // cluster boundary to avoid loading an unneeded data sector.
            uint64_t size=(uint64_t)u->file.obj.fs->csize*u->file.obj.fs->ssize,cur=f_tell(&u->file);
            uint64_t start=cur&&cur<pos?(cur-1)&~(size-1):0;
            if(pos-start>size*128)target=start+size*128;
        }
        if(f_lseek(&u->file,(FSIZE_t)target)||f_tell(&u->file)!=target)return 4;
        if(target!=pos)return 9; // Internal continuation, zero bytes transferred.
    }
    if(!write)return code(f_read(&u->file,b,part,done));
    if(f_write(&u->file,b,part,done)||*done!=part)return 4;
    return 0;
}
// Check the entire remaining range before issuing a partial operation.
// In particular, never write the prefix of a FAT32 request crossing 4 GiB.
static int transfer(Client *u,unsigned h,int write,uint64_t pos,uint8_t *b,unsigned n,unsigned *done){
    *done=0;
    if(!h||h!=u->fh||!(u->access_mode&(write?2:1)))return 3;
    VOLUME_LIVE(u->fp,4);
    if(h!=u->fh)return 4;
    if(write&&readonly(u->fp))return 3;
    unsigned part=u==&remote&&n>32768?32768:n;
    if(is_nt(u->fp))return nt_io(u->fp-2,write,pos,b,n,part,done);
    if(u->fp!=0||u->access_mode!=1||fs.wflag)
        return file_bytes(u,write,pos,b,n,part,done);
    FATFS view;
    memcpy(&view,&fs,offsetof(FATFS,win));
    view.winsect=(LBA_t)-1;
    view.lfnbuf=NULL;view.dirbuf=NULL;
    u->file.obj.fs=&view;
    drop_mutex(&window);
    window=NULL;
    int result=file_bytes(u,0,pos,b,n,part,done);
    u->file.obj.fs=&fs;
    return result;
}
// Use a dedicated file handle. The firmware read can share the two NVMe
// read groups with another open file and never displaces a user cursor.
int ws_read_firmware(unsigned char *dst,unsigned len){
    if(!ready)return 2;
    Client reader={0};
    unsigned h=0,n=0;
    int r=open_handle(&reader,"/workspace/firmware/iwlwifi-8265-36.ucode",1,&h);
    if(r)return r;
    int ok=f_size(&reader.file)==len&&
           !transfer(&reader,h,0,0,dst,len,&n)&&n==len;
    return !close_handle(&reader,h)&&ok?0:1;
}
int ws_io(unsigned h,int write,uint64_t pos,uint8_t *b,unsigned n,unsigned *done){
    return transfer(&desktop,h,write,pos,b,n,done);
}
int ws_remote_io(unsigned h,int write,uint64_t pos,uint8_t *b,unsigned n,unsigned *done){
    return transfer(&remote,h,write,pos,b,n,done);
}
// Path, handle and listing queries expose identical size and mode fields.
static int attrs(unsigned p,uint64_t size,unsigned flags,unsigned *a){
    a[0]=(unsigned)size;a[2]=(unsigned)(size>>32);
    a[1]=flags&AM_DIR?0040755:0100644;
    if((flags&AM_RDO)||readonly(p))a[1]&=~0222u;
    return 0;
}
static int nt_attrs(unsigned p,int result,unsigned *a){
    if(!result&&readonly(p))a[1]&=~0222u;
    return result;
}
static int stat_handle(Client *u,const char *s,unsigned h,unsigned *a){
    a[2]=0;
    if(h){
        if(h==u->dh&&u->rootdir)return attrs(0,0,AM_DIR,a);
        if(h!=u->fh&&h!=u->dh)return 4;
        VOLUME_LIVE(h==u->fh?u->fp:u->dp,4);
        if(h==u->dh)return attrs(u->dp,0,AM_DIR,a);
        if(h!=u->fh)return 4;
        if(is_nt(u->fp))return nt_attrs(u->fp,nt_stat(u->fp-2,NULL,a),a);
        return attrs(u->fp,f_size(&u->file),0,a);
    }
    if(!s)return 3;
    if(!strcmp(s,"/"))return attrs(0,0,AM_DIR,a);
    char path[520];
    int r=resolve(s,path);
    if(r)return r;
    FILINFO f;
    unsigned p=path[0]-'0';
    if(!strcmp(s,volume_name[p]))return attrs(p,0,AM_DIR,a);
    VOLUME_LIVE(p,4);
    if(is_nt(p))return nt_attrs(p,nt_stat(p-2,path+2,a),a);
    r=code(f_stat(path,&f));
    return r?r:attrs(p,f.fsize,f.fattrib,a);
}
int ws_stat(const char *s,unsigned h,unsigned *a){return stat_handle(&desktop,s,h,a);}
int ws_remote_stat(const char *s,unsigned h,unsigned *a){return stat_handle(&remote,s,h,a);}

// A directory listing and a file have independent cursors. Let open_handle
// arbitrate the file, including per-volume ownership and hot unplug.
extern void device_turn(void);
static int blob_transfer(Client *u,unsigned h,int write,uint8_t *data,unsigned bytes){
    for(unsigned pos=0;pos<bytes;){
        unsigned n,chunk=bytes-pos;
        if(chunk>32768)chunk=32768;
        if(transfer(u,h,write,pos,data+pos,chunk,&n)||n!=chunk)return 0;
        pos+=n;
        if(pos<bytes)device_turn();
    }
    return 1;
}
unsigned ws_read_blob(int remote_io,const char *path,uint8_t **data,unsigned limit){
    Client *u=remote_io?&remote:&desktop;
    unsigned h,a[3];
    if(!data||!limit||open_handle(u,path,1,&h))return 0;
    unsigned volume=u->fp,rev=ws_revision(volume);
    int ok=!stat_handle(u,NULL,h,a)&&!a[2]&&a[0]&&a[0]<=limit&&(a[1]&0170000)==0100000;
    uint8_t *buf=*data;
    if(ok){
        if(!buf)buf=native_pages(1+(a[0]-1)/4096);
        else if(a[0]!=limit)ok=0;
        if(ok)ok=buf&&blob_transfer(u,h,0,buf,a[0]);
    }
    if(close_handle(u,h)||!ok||rev!=ws_revision(volume)){
        if(!*data&&buf)native_release(buf);
        return 0;
    }
    *data=buf;
    return a[0];
}
int ws_create_blob(int remote_io,const char *path,uint8_t *data,unsigned bytes){
    Client *u=remote_io?&remote:&desktop;
    unsigned h;
    if(!data||!bytes||open_handle(u,path,2|8|32,&h))return 1;
    int ok=blob_transfer(u,h,1,data,bytes);
    return close_handle(u,h)||!ok?2:0;
}
static int list_next(Client *u,unsigned h,char *name,unsigned *a){
    a[2]=0;
    if(!h||u->dh!=h)return 4;
    if(u->rootdir){
        while(u->root_index<FF_VOLUMES){
            unsigned i=u->root_index++;
            if(!mounted(i))continue;
            strcpy(name,volume_name[i]+1);
            return attrs(i,0,AM_DIR,a);
        }
        return 1;
    }
    VOLUME_LIVE(u->dp,4);
    if(h!=u->dh)return 4;
    FILINFO f;
    if(is_nt(u->dp))return nt_attrs(u->dp,nt_next(u->dp-2,name,a),a);
    int r=code(f_readdir(&u->dir,&f));
    if(r||!f.fname[0])return r?r:1;
    _Static_assert(sizeof f.fname<=256,"filesystem name buffer");
    strcpy(name,f.fname);
    return attrs(u->dp,f.fsize,f.fattrib,a);
}
extern void directory_turn(void);
int ws_next(unsigned h,char *name,unsigned *a){
    static unsigned steps;
    int rc;
    do{
        rc=list_next(&desktop,h,name,a);
        if(rc&&rc!=9)return rc;
        if(!(++steps&7)){
            directory_turn();
            if(h!=desktop.dh)return 4;
        }
    }while(rc==9);
    return 0;
}
int ws_remote_next(unsigned h,char *name,unsigned *a){return list_next(&remote,h,name,a);}
// A page bookmark contains offsets only. Reopen for permissions and a fresh
// lock on every page. Never restore across a mount, directory or content change.
typedef struct {
    unsigned page,vol,revision;
    union {
        struct {DWORD first,offset,cluster;LBA_t sector;WORD mount;} fat;
        NtCursor nt;
    };
} PageMark;
int ws_page(unsigned h,unsigned page,int save){
    static PageMark pages[8];
    if(!page||!h||h!=desktop.dh||desktop.rootdir)return 0;
    unsigned p=desktop.dp;
    VOLUME_LIVE(p,0);
    if(h!=desktop.dh)return 0;
    if((remote.fh&&remote.fp==p&&(remote.access_mode&2))||
       (desktop.fh&&desktop.fp==p&&(desktop.access_mode&2)))return 0;
    PageMark *m=pages+(page%8);
    if(!save&&(m->page!=page||m->vol!=p||m->revision!=changes[p]))return 0;
    if(is_nt(p)){
        if(!nt_cursor(p-2,&m->nt,save))return 0;
    }else{
        DIR *d=&desktop.dir;
        if(save){
            if(!d->sect)return 0;
            m->fat.first=d->obj.sclust;m->fat.mount=d->obj.id;
            m->fat.offset=d->dptr;m->fat.cluster=d->clust;m->fat.sector=d->sect;
        }else{
            if(m->fat.first!=d->obj.sclust||m->fat.mount!=d->obj.id)return 0;
            d->dptr=m->fat.offset;d->clust=m->fat.cluster;d->sect=m->fat.sector;
            d->dir=d->obj.fs->win+d->dptr%d->obj.fs->ssize;
        }
    }
    if(save){m->page=page;m->vol=p;m->revision=changes[p];}
    return 1;
}
int ws_change(unsigned op,const char *s,const char *to){
    char path[520],dest[520];
    if(resolve(s,path))return 3;
    unsigned p=path[0]-'0';
    if(!strcmp(s,volume_name[p]))return 3;
    VOLUME_LIVE(p,4);
    if(readonly(p))return 3;
    if(auditing(p)||(is_nt(p)&&volume_busy(p)))return 4;
    if(op==18&&(resolve(to,dest)||dest[0]!=path[0]||!strcmp(to,volume_name[p])))return 3;
    volume_changed(p);
    if(is_nt(p))return nt_change(p-2,op,path+2,op==18?dest+2:NULL);
    if(op==14)return code(f_mkdir(path));
    if(op==18)return code(f_rename(path,dest));
    FILINFO f;
    int r=code(f_stat(path,&f));
    if(r)return r;
    if((op==15&&!(f.fattrib&AM_DIR))||(op==13&&(f.fattrib&AM_DIR)))return 4;
    return op==13||op==15?code(f_unlink(path)):8;
}
void ws_disable(void){ready=efi_ready=0;}

// Telemetry never goes to disk or borrows a live filesystem window.
int volume_space(unsigned index,uint64_t *total,uint64_t *available){
    if(index>=FF_VOLUMES||!mounted(index))return 0;
    SpaceSnapshot *s=snapshot+index;
    if(!volume_gate[index].holder)space_refresh(index);
    if(!s->total)return 0;
    *total=s->total;*available=s->free;
    return 1;
}

unsigned usb_volume_type(unsigned i){
    return i<USB_MOUNTS&&usb_ready[i]?(media[i].nt?5:usb_fs[i].fs_type):0;
}
