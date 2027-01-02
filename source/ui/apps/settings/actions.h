enum { OPEN_MONITOR, WALL_ALPINE, WALL_SOLID, TOGGLE_CLOCK, SCREEN_SAVER, OPEN_FILES,
       OPEN_DEVICES, CPU_MONITOR, CPU_DOWN, CPU_UP, CPU_MAX };
// Keyboard shortcuts, pointer targets and labels share a single action list.
typedef struct {uint8_t section,key;Button bounds;char label[20];} SettingAction;
static const SettingAction settings_actions[]={
    [OPEN_MONITOR]={SEC_SYSTEM,HID_ENTER,{0,230,146},"Performance"},
    [OPEN_DEVICES]={SEC_SYSTEM,0,{156,230,175},"Device Manager"},
    [WALL_ALPINE] ={SEC_DISPLAY,HID_A,{0,0,80},"Alpine"},
    [WALL_SOLID]  ={SEC_DISPLAY,HID_S,{89,0,73},"Solid"},
    [TOGGLE_CLOCK]={SEC_DISPLAY,HID_C,{171,0,114},"Hide clock"},
    [SCREEN_SAVER]={SEC_DISPLAY,HID_B,{294,0,218},"Screen saver (B)   "},
    [OPEN_FILES]  ={SEC_STORAGE,HID_ENTER,{0,180,128},"Computer"},
    [CPU_MONITOR] ={SEC_CPU,HID_ENTER,{355,150,120},"Performance"},
    [CPU_DOWN]    ={SEC_CPU,HID_LEFT,{0,150,116},"-" PROFILE_TEXT(PLATFORM_FREQ_STEP) " MHz"},
    [CPU_UP]      ={SEC_CPU,HID_RIGHT,{125,150,116},"+" PROFILE_TEXT(PLATFORM_FREQ_STEP) " MHz"},
    [CPU_MAX]     ={SEC_CPU,HID_M,{250,150,96},"Max"},
};
enum { SETTING_ACTIONS=sizeof settings_actions/sizeof settings_actions[0] };
static int settings_visible(int i){
    return settings_actions[i].section==desk.section&&(i<CPU_DOWN||panel.freq_limit);
}
static Bounds settings_body(Bounds b){
    return (Bounds){b.x+SIDE+26,b.y+CONTENT_Y+88,b.w-SIDE-44,b.h-CONTENT_Y-118};
}
#include "sound.h"
#include "wireless.h"
#include "bluetooth.h"
static void settings_visit(int n,int history){
    if(desk.section==SEC_DISPLAY&&timing.remaining)return;
    if(!history&&(n<0||n>=SECTIONS||n==desk.section))return;
    about.next=0;
    if(n>=0){
        if(n==SEC_ABOUT&&!history)about.offset=0;
        desk.last_section=history<0?-1:desk.section;
        desk.next_section=history<0?desk.section:-1;
        wireless_cancel();
        if(desk.drag==DRAG_LEVEL)desk.drag=DRAG_NONE;
        desk.section=n;
    }
    sound_action(desk.section==SEC_SOUND?SOUND_OPEN:SOUND_CLOSE,0,0);
    device_sync();
}
static void select_section(int n){settings_visit(n,0);}
static void settings_history(int forward){
    settings_visit(forward?desk.next_section:desk.last_section,forward?1:-1);
}
static void change_wall(int solid){
    desk.solid=solid||!desk.wall;
    canvas_background(desk.solid?NULL:desk.wall);
}
static void settings_action(int action){
    switch(action){
    case OPEN_DEVICES:nav_open(GO_SETTINGS+SEC_DEVICES);break;
    case OPEN_MONITOR:case CPU_MONITOR:task_view.page=TM_PERFORMANCE;nav_open(APP_MONITOR);break;
    case WALL_ALPINE:if(desk.wall)change_wall(0);break;
    case WALL_SOLID:change_wall(1);break;
    case TOGGLE_CLOCK:desk.clock_off=!desk.clock_off;break;
    case SCREEN_SAVER:{
        unsigned next=blank_index(desk.blank_minutes)+1;
        desk.blank_minutes=next<sizeof blank_options?blank_options[next]:0;
        break;
    }
    case OPEN_FILES:nav_open(GO_COMPUTER);break;
    case CPU_DOWN:case CPU_UP:case CPU_MAX:
        if(panel.freq_limit){
            int max=panel.freq_limit,min=max==100?1:PLATFORM_FREQ_MIN;
            int step=max==100?5:PLATFORM_FREQ_STEP;
            int target=desk.last_target?desk.last_target:max;
            ui_frequency(action==CPU_MAX?max:clamp_value(target+(action==CPU_UP?step:-step),min,max));
        }
        break;
    }
#ifdef NATIVE_OUTPUT
    if(action==WALL_SOLID||action==TOGGLE_CLOCK||action==SCREEN_SAVER||
       (action==WALL_ALPINE&&desk.wall))save_desktop();
#endif
}
static Scroll settings_scroll(Bounds b){
    if(desk.section==SEC_BLUETOOTH)return bt_rows(settings_body(b),bt_current(0).radio);
    if(desk.section==SEC_WIFI)return wireless_scroll(settings_body(b));
    if(desk.section==SEC_ABOUT)return about_scroll(b);
    if(desk.section==SEC_DEVICES)return device_scroll(b);
    return (Scroll){0};
}
static int settings_wheel(Bounds b,int wheel,int x){
    if(x>=b.x+SIDE&&(desk.section==SEC_ABOUT||desk.section==SEC_DEVICES||desk.section==SEC_WIFI||desk.section==SEC_BLUETOOTH))return 0;
    select_section(clamp_value(desk.section-wheel,0,SECTIONS-1));
    return 1;
}
static int settings_close(void){
    if(desk.section==SEC_DISPLAY&&timing.remaining){
        mode_confirm(0);
        if(timing.remaining)return 0;
    }
    sound_action(SOUND_CLOSE,0,0);about.next=0;about.offset=0;return 1;
}
static void settings_key(int key,int mods){
    if(desk.section==SEC_DISPLAY&&timing.remaining){
        if(!(mods&KEY_REPEAT)&&(key==HID_ESC||key==HID_K))mode_confirm(key==HID_K);
        return;
    }
    if(desk.drag==DRAG_MONITOR){
        if(key==HID_ESC)desk.drag=DRAG_NONE;
        return;
    }
    if(desk.section==SEC_DISPLAY&&(mods&MOD_SHIFT)&&(key==HID_UP||key==HID_DOWN)){
        display_key(key,mods);return;
    }
    if((mods&KEY_REPEAT)&&desk.section==SEC_CPU&&(key==HID_RIGHT||key==HID_LEFT||key==HID_M))return;
    if(desk.section==SEC_WIFI&&wifi_prompt.name[0]){wireless_key(key,mods);return;}
    if(key==HID_ESC){win_action(APP_SETTINGS,WIN_CLOSE);return;}
    if(desk.section==SEC_DEVICES&&!(mods&(MOD_ALT|MOD_CTRL))){
        if(key==HID_S&&!(mods&(KEY_REPEAT|MOD_SHORTCUT))){store_focus(device_package());return;}
        if((mods&KEY_REPEAT)&&(key==HID_SPACE||key==HID_ENTER))return;
        if(tree_key(&manager.tree,device_area(desk.windows[APP_SETTINGS].b),key))return;
    }
    if(desk.section==SEC_ABOUT&&!(mods&(MOD_ALT|MOD_CTRL))){
        Bounds b=desk.windows[APP_SETTINGS].b;
        if(key==HID_SPACE){if(!(mods&KEY_REPEAT))about_toggle(b);return;}
        if(scroll_key(about_scroll(b),key))return;
    }
    if(desk.section==SEC_WIFI&&!(mods&(MOD_ALT|MOD_CTRL))&&wireless_key(key,mods))return;
    if(desk.section==SEC_BLUETOOTH&&!(mods&MOD_SHORTCUT)){
        if(key==HID_R||key==HID_N||key==HID_ENTER){
            if(!(mods&KEY_REPEAT))bt_action(key==HID_N);
            return;
        }
        if(scroll_key(settings_scroll(desk.windows[APP_SETTINGS].b),key))return;
    }
    int section=desk.section;
    int row_keycode=key==HID_PAGE_UP?HID_UP:key==HID_PAGE_DOWN?HID_DOWN:key;
    if(cycle_row(&section,SECTIONS,row_keycode,mods))select_section(section);
    else if((mods&MOD_ALT)&&(key==HID_LEFT||key==HID_RIGHT))settings_history(key==HID_RIGHT);
    else if(desk.section==SEC_SOUND)sound_key(key,mods);
    else if(desk.section==SEC_MOUSE&&!(mods&MOD_SHORTCUT)&&(key==HID_LEFT||key==HID_RIGHT))
        pointer_step(panel.pointer_step+(key==HID_RIGHT?1:-1));
    else{
        if(desk.section==SEC_DISPLAY)display_key(key,mods);
        for(int i=0;key&&i<SETTING_ACTIONS;i++){
            const SettingAction *a=settings_actions+i;
            if(!settings_visible(i)||a->key!=key)continue;
            if(i==SCREEN_SAVER&&(mods&(KEY_REPEAT|MOD_SHORTCUT)))return;
            settings_action(i);return;
        }
    }
}
static void settings_location(char *s){
    append_text(append_text(s,"Settings  /  "),sections[desk.section]);
}
static int settings_row(int i,char *title,int *selected){
    if(i>=SECTIONS)return 0;
    append_text(title,sections[i]);*selected=desk.section==i;return 1;
}
static void settings_button(int action){
    if(action==NAV_BACK||action==NAV_NEXT)settings_history(action==NAV_NEXT);
    else if(action==NAV_UP)select_section(SEC_SYSTEM);
    else if(action==NAV_ACTION)nav_open(GO_DESKTOP);
}
static int settings_enabled(int action){
    if(desk.section==SEC_DISPLAY&&timing.remaining)return 0;
    if(action==NAV_BACK)return desk.last_section>=0;
    if(action==NAV_NEXT)return desk.next_section>=0;
    if(action==NAV_UP)return desk.section!=SEC_SYSTEM;
    return action==NAV_ACTION;
}
static const NavPane settings_nav={"Desktop",NAV_DESKTOP,SECTIONS,settings_location,settings_row,select_section,settings_button,settings_enabled};
static void settings_click(Bounds b,int x,int y){
    if(desk.section==SEC_DEVICES){
        if(contains(device_package_button(b),x,y))store_focus(device_package());
        else tree_click(&manager.tree,device_area(b),x,y);
        return;
    }
    if(desk.section==SEC_ABOUT){
        if(contains(button_rect(b,about_play),x,y))about_toggle(b);
        else about.next=0;
        return;
    }
    Bounds body=settings_body(b);
    if(desk.section==SEC_DISPLAY){
        if(display_click(body,x,y))return;
        body=display_controls(body,1);
    }
    if(desk.section==SEC_WIFI){wireless_click(body,x,y);return;}
    if(desk.section==SEC_BLUETOOTH){bt_click(body,x,y);return;}
    if(desk.section==SEC_SOUND){sound_click(body,x,y);return;}
    if(desk.section==SEC_MOUSE){
        level_start(body,0,x,y);
        return;
    }
    for(int i=0;i<SETTING_ACTIONS;i++){
        const SettingAction *a=settings_actions+i;
        if(settings_visible(i)&&contains(button_rect(body,a->bounds),x,y)){
            settings_action(i);return;
        }
    }
}
