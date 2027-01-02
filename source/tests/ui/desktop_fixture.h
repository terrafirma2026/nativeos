// Host fixture. Same desktop and input path, isolated simulated hardware.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PANEL_TEST
#include "ui/panel.h"
#include "drivers/network/wifi/networks.h"
static Panel panel;
static void desktop_key(unsigned,unsigned);
static unsigned tick=10000,media,opened,entry;
static unsigned leds=1;
static void ui_locks(unsigned n){leds=n;}
#include "drivers/usb/classes/hid/keyboard.h"
#include "ui/desktop/desktop.h"
int lab_model(const char *args,uint8_t *out,unsigned cap,int remote_io){
    assert(!remote_io);
    return snprintf((char *)out,cap,"model %s",args);
}
static unsigned char *workspace_notice;
void ws_watch(unsigned char *notice){workspace_notice=notice;}
#include "hardware_fixture.h"
static int save_active;
void ws_save_begin(void){assert(!save_active&&!desk.borrowed);save_active=1;}
void ws_save_end(void){assert(save_active);save_active=0;}
static int previews;
static void sound_action(unsigned action,unsigned input,unsigned value){
    assert(!desk.borrowed);
    SoundChannel *c=&sound.channels[input];
    if(action==SOUND_PREVIEW&&!c->muted&&c->level)previews++;
    if(action==SOUND_VOLUME)c->level=value;
    if(action==SOUND_MUTE)c->muted=!c->muted;
    if(action==SOUND_SELECT&&c->count)c->selected=(c->selected+1)%c->count;
    if(action==SOUND_CLOSE)sound.channels[1].muted=1;
}
static unsigned remote_opened;
int ws_all_idle(void){return !opened&&!remote_opened;}
static int power_calls,power_off;
static const char *ui_power(int off){assert(!desk.borrowed);power_calls++;power_off=off;return NULL;}
static unsigned long long ui_ms(void){return tick;}
static int ui_diagnostic(unsigned code,unsigned char *b,unsigned cap){assert(!desk.borrowed);return snprintf((char*)b,cap,"Device report %u",code);}
static int ui_frequency(unsigned n){assert(!desk.borrowed);desk.last_target=n;return 1;}
static int scan_requests;
static void wifi_load(int start){assert(!desk.borrowed&&start==WIFI_UI_SCAN);scan_requests++;}
static int ui_wifi_busy(void){return 0;}
static void ui_wifi_stop(void){}
static int join_requests;
static int ui_wifi_join(const char *name,const char *pass){
    assert(!strcmp(name,"test")&&!strcmp(pass,"aaaaaaaa"));
    join_requests++;return 1;
}
static const char *ui_wifi_status(void){return "No supported radio";}
static void ui_metrics(void){assert(!desk.borrowed);desk.last_target=3100;copy_text(desk.time,10,"14:36");}
static int ui_keys(char *out){(void)out;return 0;}
#ifndef DRIVE_TEST
static int ui_media(void){return media;}
static void refresh_devices(void){
    for(unsigned i=0;i<MOUNTS;i++)file_devices[i]=drive_view(i);
}
#endif
#ifndef DOCUMENT_TEST
unsigned ws_revision(unsigned vol){(void)vol;return media;}
int volume_space(unsigned i,uint64_t *total,uint64_t *available){
    assert(!desk.borrowed);
    if(i>2)return 0;
    *total=panel.total[i];*available=panel.available[i];return 1;
}
int ws_idle(void){return !opened;}
static int root,desktop_folder;
int ws_open(const char *s,unsigned flags,unsigned *h){
    assert(!desk.borrowed);
    if(opened)return 4;
    desktop_folder=same_text(s,DESKTOP_PATH);root=same_text(s,"/");entry=0;opened=*h=flags;return 0;
}
int ws_close(unsigned h){assert(!desk.borrowed);assert(h==opened);opened=0;return 0;}
int ws_next(unsigned h,char *name,unsigned *a){
    assert(!desk.borrowed);
    assert(h==64);if(desktop_folder)return 1;
    const char *n[]={"workspace","efi","usb","Projects","Notes","Samples","README.txt"};
    if(entry>=(root?3:4))return 1;
    strcpy(name,n[entry+(root?0:3)]);a[0]=entry==3?124:0;a[1]=entry==3?0100644:0040755;a[2]=0;entry++;return 0;
}
int ws_stat(const char *s,unsigned h,unsigned *a){assert(!desk.borrowed);if(mount_id(s)>2)return 2;(void)h;a[0]=a[2]=0;a[1]=0040755;return 0;}
int ws_change(unsigned op,const char *s,const char *t){assert(!desk.borrowed);(void)op;(void)s;(void)t;return 0;}
int ws_io(unsigned h,int wr,uint64_t off,uint8_t *b,unsigned n,unsigned *done){
    assert(!desk.borrowed);
    assert(h==1&&!wr&&!off&&n>5);memcpy(b,"hello",5);*done=5;return 0;
}
#endif
