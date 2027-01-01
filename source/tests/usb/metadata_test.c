// Exercise the real allocation routines with a RAM-only metadata window.
#include <assert.h>
#include <stdio.h>
#include "filesystem/fatfs/ff.c"
#include "filesystem/workspace.c"

static BYTE image[16 * 512];
static unsigned turns,fail_sector;
void device_turn(void){turns++;}
int lab_blocks(int write,uint32_t sector,unsigned n,uint8_t *buf){
    assert(n==1&&sector<16);
    if(sector==fail_sector)return 0;
    if(write)memcpy(image+sector*512,buf,512);
    else memcpy(buf,image+sector*512,512);
    return 1;
}
int esp_blocks(int w,uint32_t s,unsigned n,uint8_t *b){return 0;}
int usb_blocks(unsigned i,uint32_t s,unsigned n,uint8_t *b){return 0;}
int usb_store(unsigned i,uint32_t s,unsigned n,const uint8_t *b){return 0;}
int usb_flush(unsigned i){return 0;}
int nt_cursor(unsigned i,NtCursor *c,int save){return 0;}

static void reset_volume(unsigned type,unsigned count){
    fs=(FATFS){.fs_type=type,.ssize=512,.id=7,.csize=1,.n_fatent=count+2,.bitbase=1,
               .fatbase=1,.free_clst=0xffffffff,.winsect=0xffffffff};
    FatFs[0]=&fs;turns=fail_sector=0;
}
static void count_free(void){
    for(unsigned i=512;i<sizeof image;i++)image[i]=(BYTE)(i*71+i/97);
    for(unsigned tail=0;tail<64;tail++){
        unsigned count=8192+tail,expected=0;
        reset_volume(FS_EXFAT,count);
        for(unsigned i=0;i<count;i++)expected+=!(image[512+i/8]&(1u<<(i&7)));
        DWORD n;FATFS *f;
        assert(!f_getfree("0:",&n,&f)&&f==&fs&&n==expected);
        assert(turns==1+(tail!=0));
        turns=0;
        assert(!f_getfree("0:",&n,&f)&&n==expected&&!turns);
    }
    DWORD n;FATFS *f;
    reset_volume(FS_EXFAT,9000);fail_sector=2;
    assert(f_getfree("0:",&n,&f)==FR_DISK_ERR&&fs.free_clst==0xffffffff);
    reset_volume(FS_FAT32,1024);
    memset(image,0,sizeof image);memset(image+512,0xff,8);
    assert(!f_getfree("0:",&n,&f)&&n==1024&&turns==8);
}
static void remove_extent(void){
    for(unsigned trim=0;trim<=1;trim++){
        reset_volume(FS_EXFAT,12288);
        memset(image,0xff,sizeof image);
        fs.free_clst=0;
        FFOBJID file={.fs=&fs,.sclust=5,.stat=2,.objsize=9000*512+11};
        unsigned start=5+trim*89;
        assert(!remove_chain(&file,start,trim?start-1:0)&&!sync_window(&fs));
        assert(turns==2&&file.stat==trim*2&&fs.free_clst==9006-start);
        for(unsigned j=0;j<12288;j++){
            int set=(image[512+j/8]>>(j&7))&1;
            assert(set==(j+2<start||j+2>=9006));
        }
        assert(!change_bitmap(&fs,start,9006-start,1)&&!sync_window(&fs));
        for(unsigned j=0;j<sizeof image;j++)assert(image[j]==0xff);
        assert(change_bitmap(&fs,start,9006-start,1)==FR_INT_ERR);
    }
    FFOBJID bad={.fs=&fs,.sclust=5,.stat=2,.objsize=12288*512};
    assert(remove_chain(&bad,5,0)==FR_INT_ERR);
    reset_volume(FS_EXFAT,12288);
    FFOBJID file={.fs=&fs,.sclust=2,.stat=2,.objsize=8192*512};
    fs.free_clst=0;fail_sector=2;
    assert(remove_chain(&file,2,0)==FR_DISK_ERR&&fs.free_clst==0xffffffff);
    reset_volume(FS_FAT16,10000);
    fs.free_clst=0;
    for(unsigned c=2;c<514;c++)st_16(image+512+2*c,c==513?0xffff:c+1);
    assert(!remove_chain(&file,2,0)&&!sync_window(&fs));
    assert(turns==4&&fs.free_clst==512);
    for(unsigned c=2;c<514;c++)assert(!ld_16(image+512+2*c));
}
static void pages(void){
    reset_volume(FS_FAT16,10000);
    fs.n_rootdir=64;fs.dirbase=5;
    memset(image,0,sizeof image);
    for(unsigned i=0;i<48;i++){
        char name[12];snprintf(name,sizeof name,"ITEM%04uTXT",i);
        memcpy(image+512*5+i*32,name,11);
    }
    desktop.dh=1;
    DIR *d=&desktop.dir;FILINFO item;
    assert(!f_opendir(d,"0:/"));
    for(unsigned i=0;i<16;i++)assert(!f_readdir(d,&item));
    assert(ws_page(1,1,1)&&!f_closedir(d));
    assert(!f_opendir(d,"0:/")&&ws_page(1,1,0));
    assert(!f_readdir(d,&item)&&!strcmp(item.fname,"ITEM0016.TXT"));
    assert(!ws_page(2,1,0)&&!ws_page(1,9,0));
    d->obj.sclust=3;assert(!ws_page(1,1,0));d->obj.sclust=0;
    d->obj.id++;assert(!ws_page(1,1,0));d->obj.id--;
    remote.fh=2;remote.access_mode=2;assert(!ws_page(1,1,0));remote.fh=0;
    unsigned char notice=0;
    ws_watch(&notice);
    volume_changed(1);assert(!notice);
    volume_changed(0);assert(notice&&!ws_page(1,1,0)&&!f_closedir(d));
    ws_watch(NULL);
}
static void driver_entries(void){
    reset_volume(FS_FAT16,10000);
    fs.n_rootdir=32;fs.dirbase=5;fs.database=7;
    memset(image,0,sizeof image);
    BYTE *root=image+512*5,*dir=image+512*7;
    memcpy(root,"DRIVERS    ",11);
    root[DIR_Attr]=AM_DIR;root[DIR_FstClusLO]=2;
    memcpy(dir,"001     NXD",11);
    dir[DIR_NTres]=16; // External FAT tools can preserve a lowercase extension.
    memcpy(dir+32,"PENDING TMP",11);
    memcpy(dir+64,"003     NXD",11);
    uint8_t found[3]={0};
    ready=1;
    assert(ws_driver_scan(found,3)&&found[0]&&!found[1]&&found[2]);
    ready=0;
}
int main(void){
    count_free();remove_extent();pages();driver_entries();
    puts("PASS metadata checkpoints, partial bitmap tails, exFAT truncation, page restore and invalidation");
}
