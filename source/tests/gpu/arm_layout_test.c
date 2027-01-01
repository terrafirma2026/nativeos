// Exercise the real desktop layout with synthetic, independent ARM scanouts.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define NATIVE_ARM64 1
#define BOARD_OUTPUTS 2
#include "drivers/gpu/arm_display.h"
#include "drivers/gpu/output.h"
#include "display/strips.h"
#include "ui/adapters/displays.h"

ArmConnector arm_ports[BOARD_OUTPUTS];
Display arm_extra;
unsigned arm_port_revision;
static struct {int showing,dirty,frame;} desk;
static struct {int mx,my,pointer;} panel;
static struct {int valid;} canvas,*surface=&canvas;
static unsigned reflows;
static void display_reflow(void){reflows++;}
static Damage desktop_primary(void){
    Damage d={0,0,screen.width,screen.height};
    ui_primary_rect(&d);
    return d;
}
#define shown(id) 0
static void device_sync(void){}
static void copy_text(char *dst,unsigned cap,const char *text){
    assert(strlen(text)<cap);
    strcpy(dst,text);
}
void board_detect(void){}
static struct {unsigned scale;const char *message;} displays={.scale=100};
#include "ui/adapters/framebuffer.h"
#define BOARD_DISPLAY_ADAPTER 0x3588
#include "ui/adapters/display_profile.h"
static struct {DisplayProfile profile[DISPLAY_PROFILES];} preferences;
static unsigned saves,live;
static int portable_live(void){return live;}
static void settings_changed_later(void){saves++;}
#include "ui/adapters/display_store.h"

int main(void){
    static uint32_t a[1024*768],b[816*600];
    screen=(Display){a,1024,768,1024,0};
    arm_ports[0]=(ArmConnector){screen,1,1,"Left",11};
    arm_ports[1]=(ArmConnector){{b,800,600,816,0},1,1,"Right",12};
    arm_surfaces(1);
    UiMonitor m[DISPLAY_MAX];
    UiMode mode;
    unsigned current;
    assert(ui_monitors(m)==2&&screen.width==1824&&outputs.count==2);
    assert(ui_modes(2,&mode,&current)&&mode.width==800&&mode.height==600);
    assert(!strcmp(m[1].name,"HDMI 1 Right")&&m[0].primary&&m[1].x==1024);
    desk.showing=panel.pointer=1;
    panel.mx=1029;panel.my=12;
    m[0].primary=0;m[1].primary=1;m[1].x=0;m[0].y=600;
    desk.frame=1;assert(!ui_arrange(m,2));desk.frame=0;
    assert(ui_arrange(m,2)&&reflows==1&&panel.mx==5&&panel.my==12);
    assert(screen.height==1368&&desktop_primary().w==800);
    displays.scale=75;
    live=1;save_display();assert(!saves);
    live=0;save_display();assert(saves==1&&preferences.profile[0].main==2);
    unsigned rev=ui_display_revision();
    strcpy(arm_ports[1].model,"Renamed");arm_port_revision++;
    assert(!ui_arrange(m,2));
    arm_rescan();
    assert(reflows==1&&ui_display_revision()!=rev&&ui_monitors(m)==2);
    assert(m[1].primary&&m[0].y==600&&!strcmp(m[1].name,"HDMI 1 Renamed"));
    arm_ports[0].present=0;arm_port_revision++;arm_rescan();
    assert(ui_monitors(m)==1&&screen.pixels==b&&screen.pitch==816&&m[0].id==2);
    arm_ports[1].present=0;arm_port_revision++;arm_rescan();
    assert(!ui_monitors(m)&&!outputs.count&&screen.pixels==a&&screen.width==1024);
    arm_ports[0].present=arm_ports[1].present=1;
    displays.scale=100;
    arm_ports[1].sink=0;arm_port_revision++;arm_rescan();
    assert(ui_monitors(m)==2&&m[0].primary&&displays.scale==100);
    arm_ports[1].sink=99;arm_port_revision++;arm_rescan();
    assert(ui_monitors(m)==2&&m[0].primary&&displays.scale==100);
    arm_ports[1].sink=12;arm_port_revision++;arm_rescan();
    assert(ui_monitors(m)==2&&m[1].primary&&displays.scale==75&&m[0].y==600);
    arm_ports[1].present=0;arm_port_revision++;arm_rescan();
    arm_ports[1].present=1;arm_ports[1].sink=0;arm_port_revision++;arm_rescan();
    displays.scale=100;save_display();assert(saves==1&&displays.message);
    arm_ports[1].sink=12;arm_port_revision++;arm_rescan();
    assert(ui_monitors(m)==2&&m[0].primary&&displays.scale==100);
    puts("PASS ARM profiles, Live, missing or replaced sink, delayed restore and edit during probe");
    arm_ports[1].mode=arm_ports[0].mode;
    arm_surfaces(1);
    assert(ui_monitors(m)==2&&m[1].mirrored&&!m[1].selectable&&outputs.count==1);
    arm_ports[1].mode=(Display){0};
    arm_surfaces(1);
    assert(ui_monitors(m)==2&&!m[1].active&&!ui_modes(2,&mode,&current));
    arm_ports[0].mode=(Display){0};
    arm_surfaces(0);
    assert(!gpu_count&&!outputs.count&&ui_monitors(m)==2&&!m[0].active);
    arm_ports[1].mode=(Display){b,800,600,816,0};
    arm_port_revision++;framebuffer_update();
    assert(gpu_count==1&&outputs.count==1&&gpu_fb[0].mode.pixels==b);
    arm_ports[0].mode=(Display){a,1024,768,1024,0};
    arm_port_revision++;framebuffer_update();
    assert(gpu_count==2&&outputs.count==2&&arm_slot[1]==0&&arm_slot[0]==1);
    puts("PASS offscreen desktop, late HDMI activation and stable scanout slots");
    puts("PASS ARM primary, rearrangement, delayed EDID, detach, clone and inactive connector");
}
