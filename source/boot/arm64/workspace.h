#include "drivers/storage/sd/card.h"
// ARM installations share one partition layout. Only the disk
// whose boot command selected it may supply a persistent workspace.
enum { DATA_LBA=133120, DATA_MIN=262144 };
static uint32_t data_blocks;
static int persistent;
static unsigned boot_usb=X_MOUNTS;
static int is_workspace(unsigned i){return i==boot_usb;}
static const char *wanted;
extern int ws_mount(void);
extern void ws_disable(void);
const char *board_media(void){return persistent==CARD_EMMC?"eMMC":persistent==ARM_NVME?"NVMe":persistent==ARM_USB?"USB":persistent?"microSD":"RAM";}
int portable_live(void){return persistent?0:LIVE_DIRECT;}
unsigned portable_seed(const uint8_t **out){*out=NULL;return 0;}
unsigned workspace_sector_size(void){return 512;}
int workspace_sync(void){return persistent!=ARM_USB||usb_flush(boot_usb);}
#ifdef BOARD_NVME_WORKSPACE
#include "drivers/storage/nvme/arm.h"
#endif
static int raw_blocks(int wr,uint32_t s,unsigned n,uint8_t *b){
#ifdef BOARD_NVME_WORKSPACE
    if(persistent==ARM_NVME)return nv_blocks(wr?LAB_WRITE:LAB_READ,s,n,b);
#endif
    s+=DATA_LBA;
    if(persistent==card.kind)return card_blocks(wr,s,n,b);
    return usb_transfer(boot_usb,s,n,b,wr);
}
int lab_blocks(int wr,uint32_t s,unsigned n,uint8_t *b){
    if(!persistent)return live_blocks(wr,s,n,b);
    if(!b||!n||s>=data_blocks||n>data_blocks-s)return 0;
#ifdef BOARD_ACTIVITY
    BOARD_ACTIVITY(1);
#endif
    int ok=raw_blocks(wr,s,n,b);
#ifdef BOARD_ACTIVITY
    BOARD_ACTIVITY(0);
#endif
    return ok;
}
int esp_blocks(int wr,uint32_t s,unsigned n,uint8_t *b){(void)wr;(void)s;(void)n;(void)b;return 0;}
static int volume_matches(const uint8_t *b,uint64_t capacity){
    uint32_t blocks=u32le(b+474);
    if(memcmp(b+384,"NativeOS Pi v1",14)||b[510]!=85||b[511]!=170||
       b[450]!=12||b[466]!=12||u32le(b+454)!=2048||u32le(b+458)!=131072||
       u32le(b+470)!=DATA_LBA||blocks<DATA_MIN||(uint64_t)DATA_LBA+blocks>capacity)return 0;
    for(int i=478;i<510;i++)if(b[i])return 0;
    data_blocks=blocks;
    return 1;
}
static int mount_data(void){
    uint8_t b[512];
    return lab_blocks(0,0,1,b)&&!memcmp(b+71,"NATIVEPI   ",11)&&u32le(b+32)==data_blocks&&
        !b[11]&&b[12]==2&&b[510]==85&&b[511]==170&&ws_mount();
}
static IoWork *workspace_wake;
static int claim_workspace(unsigned i){
    uint8_t b[512];
    if(!wanted||persistent||!usb_can_write(i)||
       !usb_blocks(i,0,1,b)||!wanted||persistent||memcmp(b+400,wanted,16)||!volume_matches(b,usb_capacity(i)))return 0;
    boot_usb=i;persistent=ARM_USB;
    int mounted=mount_data();
    io_signal(&workspace_wake);
    if(!mounted){persistent=0;boot_usb=X_MOUNTS;return 0;}
    wanted=NULL;
    arm_log("USB workspace ready\n");
    return 1;
}
static void lost_workspace(unsigned i){
    if(i!=boot_usb)return;
    boot_usb=X_MOUNTS;
    ws_disable();
    arm_log("USB workspace disconnected\n");
}
// Once the matched disk starts mounting, it owns the filesystem until
// completion. Never format a RAM workspace underneath an active mount.
static int workspace_wait(void *ctx,Engine *e){
    if(!wanted)return IO_DONE;
    if(!persistent&&delay_step(ctx,e)==IO_DONE)return IO_TIMEOUT;
    io_listen(&workspace_wake);
    return IO_PENDING;
}
static void open_workspace(const BoardStorage *board){
    if(card.base&&board->workspace==card.kind){
        uint8_t b[512];
        int emmc=card.kind==CARD_EMMC;
        if(card_start()&&card_blocks(0,0,1,b)&&
           (card.kind==CARD_SD||!memcmp(b+400,board->disk_id,16))&&volume_matches(b,card_sectors)){
            persistent=card.kind;
            if(lab_blocks(0,data_blocks-1,1,b)&&mount_data()){
                arm_device[card.slot].driver=card_driver();
                arm_log(emmc?"eMMC workspace ready\n":card.kind==CARD_SD?"SD workspace ready\n":"microSD workspace ready\n");
                return;
            }
            persistent=0;
        }
        arm_log(emmc?"eMMC workspace unavailable, using RAM\n":"microSD workspace unavailable, using RAM\n");
    }
#ifdef BOARD_NVME_WORKSPACE
    if(board->workspace==ARM_NVME){
        const uint8_t *mbr=nv_boot_sector();
        if(mbr&&!memcmp(mbr+400,board->disk_id,16)&&volume_matches(mbr,nv.vol.disk.blocks)){
            persistent=ARM_NVME;
            nv.stage=20;
            lab_enabled=1;
            if(mount_data()){
                arm_device[board_nvme.slot].driver="NVMe";
                arm_log("NVMe workspace ready\n");return;
            }
            lab_enabled=0;
            persistent=0;
        }
        arm_log("NVMe workspace unavailable, using RAM\n");
    }
#endif
    if(board->workspace==ARM_USB&&usb_storage_host()){
        wanted=board->disk_id;
        UINT64 end=ticks()+ticks_seconds(10);
        if(io_await(workspace_wait,&end,NULL)==IO_DONE)return;
        wanted=NULL;
        arm_log("USB workspace unavailable, using RAM\n");
    }
    // Persistent mounts return above. Only Live and missing disks need a RAM volume.
    uint8_t *ram=(void *)(uintptr_t)pages_get(LIVE_SECTORS/8,0);
    if(ram){
        memset(ram,0,LIVE_SECTORS*512);
        if(live_mount(ram)){arm_log("RAM workspace ready\n");return;}
        live_ram=NULL;
        pages_put((uintptr_t)ram);
    }
    arm_log("Workspace unavailable\n");
}
