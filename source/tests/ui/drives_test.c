// Bind the native summary adapter to simulated controllers. The virtual
// mount roots are cached metadata. Any directory or disk access is a bug.
#define DRIVE_TEST
#define DOCUMENT_TEST
#include "desktop_fixture.h"
enum { X_MOUNTS=8, USB_STORAGE=8 };
typedef struct {unsigned cls,port,ready,ejected,retiring;} XSlot;
static XSlot slots[10],*usb_disk[X_MOUNTS],*a[5],*b[5];
static struct {unsigned used;XSlot **slots_used;} xhosts[]={{5,a},{5,b}};
static unsigned xhost_count=2,queries[MOUNTS],writable=~0u,unavailable;
static uint64_t hz=1000;
static uint64_t ticks(void){return tick;}
#define usb_revision media
#include "ui/adapters/usb.h"
int ws_idle(void){return !opened;}
unsigned ws_revision(unsigned i){return 0;}
int ws_stat(const char *s,unsigned h,unsigned *attr){
    int i=mount_id(s);
    assert(!h&&!desk.borrowed&&i>=0&&same_text(s,mounts[i]));
    if(unavailable==i+1)return 2;
    attr[1]=(writable>>i)&1?0040755:0040555;
    return 0;
}
int volume_space(unsigned i,uint64_t *total,uint64_t *free){
    queries[i]++;
    *total=i+100;*free=i+10;return 1;
}
int ws_open(const char *s,unsigned f,unsigned *h){abort();}
int ws_close(unsigned h){abort();}
int ws_next(unsigned h,char *s,unsigned *a){abort();}
int ws_change(unsigned op,const char *s,const char *t){abort();}
int ws_io(unsigned h,int w,uint64_t off,uint8_t *b,unsigned n,unsigned *d){abort();}
int main(void){
    tick=0;
    for(unsigned i=0;i<10;i++){
        slots[i]=(XSlot){USB_STORAGE,i%5+1,1};
        (i<5?a:b)[i%5]=slots+i;
    }
    // Overlapping port numbers, out-of-order mounts, two unmounted disks.
    for(unsigned i=0;i<X_MOUNTS;i++)usb_disk[i]=slots+(i+5)%8;
    slots[8].ready=0;slots[9].ejected=1;
    folder.ready=1;desk.windows[APP_FILES].visible=1;
    file_go("/");
    assert(browser.count==MOUNTS&&!file_devices[1].rw&&usb_at(7)==9);
    for(unsigned i=0;i<MOUNTS;i++)assert(queries[i]==1&&file_devices[i].mounted);
    for(unsigned j=0;j<4;j++){
        tick=j*6000;refresh_devices();
        for(unsigned r=2;r<4;r++){
            unsigned k=(j*2+r-2+3)%8;
            assert(panel.drive[r]==k+1&&panel.state[r]==3);
            assert(panel.available[r]==file_devices[k+2].available&&panel.total[r]==k+102);
        }
    }
    tick=0;refresh_devices();
    assert(!desk.media);
    unavailable=6;refresh_devices();assert(desk.media);desk.media=0;apps_media_changed();
    assert(browser.count==9&&panel.state[2]==2&&!panel.total[2]);
    unavailable=0;refresh_devices();assert(desk.media);desk.media=0;apps_media_changed();
    assert(browser.count==10&&panel.state[2]==3&&panel.total[2]==105);
    tick=24000;refresh_devices();
    assert(panel.state[2]==1&&panel.state[3]==4&&!panel.total[2]&&!panel.total[3]);
    // A busy cursor defers the UI topology event until it can be accepted.
    tick=0;opened=1;media++;
    usb_disk[3]=NULL;slots[0].ejected=1;
    apps_media_changed();assert(browser.count==10);
    file_list();assert(browser.media!=(unsigned)ui_media()&&opened);
    opened=0;apps_media_changed();
    assert(browser.count==9&&usb_at(3)==6&&panel.state[2]==4&&!panel.available[2]);
    slots[0].ejected=0;usb_disk[3]=slots;media++;
    writable&=~(1u<<5);apps_media_changed();
    assert(browser.count==10&&!file_devices[5].rw&&panel.drive[2]==4&&!panel.state[2]);
    slots[0].retiring=1;media++;apps_media_changed();
    assert(browser.count==9&&!file_devices[5].mounted&&panel.drive[2]==5);
    puts("PASS eight mounts, two controllers, rotating summary, ejection, busy cursor and reconnect");
}
