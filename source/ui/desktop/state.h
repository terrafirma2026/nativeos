// UI state belongs to core 0. Only consume HID events outside the USB driver.
enum { INPUT_QUEUE=48, WIN_MIN_W=732, WIN_MIN_H=472, TITLE_H=28, MENU_BAR_H=30, APP_TOP=TITLE_H+MENU_BAR_H, NAV_H=38, SIDE=176,
       CONTENT_Y=APP_TOP+NAV_H, LIST_Y=CONTENT_Y+39, BAR_H=33 };
enum { DESK_BG=0x121728, DESK_BAR=0x1b2237, DESK_EDGE=0x37445d, DESK_SEL=0x303958,
       DESK_ACCENT=0xffbe88, DESK_DIM=0xa7b5ce };
// The viewport expresses one scale for drawing and pointer targeting.
static Damage desktop_view;
static int desktop_width,desktop_height,task_y;
static int grid_x(int x){return (int)(((uint64_t)(x+1)*1600-1)/desktop_view.w);}
static int grid_y(int y){return (int)(((uint64_t)(y+1)*900-1)/desktop_view.h);}
typedef struct { int x,y,w,h; } Bounds;
static Damage desktop_primary(void){
    Damage p;
    if(!ui_primary_rect(&p))p=(Damage){0,0,screen.width,screen.height};
    return p;
}
static Bounds desktop_area(void){
    if(!desktop_view.w||!desktop_view.h)return (Bounds){0,0,desktop_width,task_y};
    Damage p=desktop_primary();
    int x=p.x?grid_x(p.x-1)+1:0,y=p.y?grid_y(p.y-1)+1:0;
    return (Bounds){x,y,grid_x(p.x+p.w-1)+1-x,grid_y(p.y+p.h-1)+1-y-BAR_H};
}
static int on_bar(int x,int y,Bounds a){
    return x>=a.x&&x<a.x+a.w&&y>=a.y+a.h&&y<a.y+a.h+BAR_H;
}
typedef struct { Bounds b,restore; int visible,minimized,full; } Window;
typedef struct { int key,mods,x,y,buttons,wheel; } UiInput;
enum { MENU_NONE, MENU_START, MENU_DESK, MENU_FILE, MENU_WINDOW, MENU_FOLDER, MENU_DRIVE, MENU_EMPTY, MENU_BAR };
enum { DRAG_NONE,DRAG_MOVE,DRAG_SIZE,DRAG_SCROLL,DRAG_LEVEL,DRAG_MONITOR };
#include "../apps/catalog.h"
#include "blank_options.h"
enum { WIN_MINIMIZE,WIN_MAXIMIZE,WIN_CLOSE };
enum { ACTION_READY=1, ACTION_HELD };
static const char sections[SECTIONS][16]={"System","Display","Network","Storage","Processor","USB","Sound","Wi-Fi","Bluetooth","Mouse","Device Manager","About"};
static struct {
    Window windows[APPS];
    int order[APPS],tab,menu,menu_x,menu_y,item,drag,owner,grab_x,grab_y,buttons;
    int section,last_section,next_section,solid,clock_off,requested;
    // Foreground writers only. Consume each cause separately so a redraw
    // cannot clear an input or storage notification received mid-frame.
    union {
        unsigned pending;
        struct { uint8_t dirty,frame,action,media; };
    };
    int last_target,showing;
    int errors,events,drops,full_mask,locks,icon,key_test;
    char held_keys[180];
    char time[10];
    unsigned rx,tx,acks,up,presents,blank_minutes;
    const uint32_t *wall;
    UiInput queue[INPUT_QUEUE];
    unsigned head,tail;
    unsigned char dispatching,borrowed,lost_pointer;
    unsigned long long last_click;
    int last_win,last_row;
} desk;
static inline void desktop_media(void){desk.media=1;}
static inline void desktop_bluetooth(void){
    if(desk.section==SEC_BLUETOOTH||desk.section==SEC_USB||desk.section==SEC_DEVICES)desk.dirty=1;
}
static inline void desktop_keys_changed(void){if(desk.key_test)desk.action=ACTION_READY;}
static inline void desktop_request(int request){desk.requested=request;desk.action=ACTION_READY;}

static int clamp_value(int a,int lo,int hi){return a<lo?lo:a>hi?hi:a;}
static int hit(int x,int y,int a,int b,int w,int h){return x>=a&&x<a+w&&y>=b&&y<b+h;}
static int same_text(const char *a,const char *b){return !__builtin_strcmp(a,b);}
static int begins(const char *s,const char *p){
    while(*p&&*p==*s){p++;s++;}return !*p;
}
static unsigned str_count(const char *s){return __builtin_strlen(s);}
static char *copy_text(char *dst,unsigned cap,const char *s){
    if(!cap)return dst;
    while(*s&&--cap)*dst++=*s++;
    *dst=0;return dst;
}
static char *ui_ip(char *s){
    static const char phase[][14]={"Starting","No link","DHCP offer","DHCP request","DHCP retry","","No adapter"};
    if(panel.phase!=NET_ONLINE)return append_text(s,phase[panel.phase]);
    for(int i=3;i>=0;i--){s=number(s,(panel.ip>>(8*i))&255);if(i)*s++='.';}
    return s;
}
static int shown(int i){
    return i>=0&&i<APPS&&desk.windows[i].visible&&!desk.windows[i].minimized;
}
static int foreground(void){
    for(int j=APPS-1;j>=0;j--)if(shown(desk.order[j]))return desk.order[j];
    return -1;
}
static int desktop_charts(void){
    for(int j=APPS-1;j>=0;j--){
        int a=desk.order[j];
        if(!shown(a))continue;
        if(a==APP_MONITOR)return 1;
        if(desk.windows[a].full)break;
    }
    return 0;
}
static void nav_open(int to);
static void desktop_draw(void);
static void desktop_start(void);
static unsigned long long ui_ms(void);
static const char *ui_wifi_status(void);
static int ui_wifi_busy(void);
static void ui_wifi_stop(void);
static int ui_wifi_join(const char *,const char *);
static void wireless_cancel(void);
static void ui_metrics(void);
static int ui_keys(char *out);
static int ui_diagnostic(unsigned code,unsigned char *buf,unsigned cap);
static int ui_frequency(unsigned target);
static int ui_media(void);

static void conceal(void);
static void win_action(int id,int action);
static void popup(int menu,int x,int y,int owner);
