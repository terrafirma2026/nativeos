// The catalogue and installed generations may change through SSH. Capture
// a coherent view once per frame. Only input actions perform store I/O.
#include "packages/list.h"
static struct {
    unsigned installed[STORE_ROWS],available[STORE_ROWS],repair;
    const char *profile,*filter;
    char status[97];
} store_view;
static int store_selected;
static void store_focus(unsigned row){
    if(!row||row>STORE_ROWS)return;
    store_selected=row-1;
    nav_open(APP_STORE);
}
static void store_snapshot(void){
#ifdef NATIVE_ELAPSED_HOST_H
    if(!shown(APP_STORE))return;
    for(unsigned i=0;i<STORE_ROWS;i++){
        store_view.installed[i]=store_installed(i);
        store_view.available[i]=store_available(i);
    }
    copy_text(store_view.status,sizeof store_view.status,store_status?store_status:"");
#ifdef NATIVE_AUDIO_PROFILE_H
    store_view.profile=ha_profile_status();
    store_view.repair=store_installed(STORE_FILTER)&&!store_ready(STORE_FILTER);
    store_view.filter=store_view.repair?"Repair the required ALC255 profile":
        ha_filter_bound()?"Active on Dell ALC255 previews":
        ha_filter_loaded()?store_view.profile:"Includes the ALC255 profile";
#endif
#endif
}
// Fit all rows above the footer, including at the minimum window size.
enum { STORE_TOP=66, STORE_ROW=STORE_ROWS==4?68:60, STORE_STATUS=STORE_TOP+STORE_ROWS*STORE_ROW+12 };
_Static_assert(APP_TOP+STORE_STATUS+5<=WIN_MIN_H-30,"Store content fits above the status bar");
static Bounds store_button(Bounds b,int i,int op){
    if(op==4)return (Bounds){b.x+b.w-240,b.y+APP_TOP+14,110,BUTTON_H};
    if(op==3)return (Bounds){b.x+b.w-121,b.y+APP_TOP+14,97,BUTTON_H};
    return (Bounds){b.x+b.w-327+op*101,b.y+APP_TOP+STORE_TOP+STORE_ROW*i+(STORE_ROW-4-BUTTON_H)/2,92,BUTTON_H};
}
static int store_enabled(int i,int op){
    unsigned have=store_view.installed[i],next=store_view.available[i];
    if(op==0)return (i!=1&&i!=STORE_TINYCC)||have;
    if(op==1)return next>have||(i==STORE_FILTER&&next&&store_view.repair);
    if(op==2)return have!=0;
    return 1;
}
static void store_choose(int i,int op){
#ifdef NATIVE_ELAPSED_HOST_H
    if(desk.borrowed)return;
    // Several commands can arrive in the same keyboard report before a
    // frame has presented the results of the preceding install or removal.
    store_snapshot();
    if(!store_enabled(i,op))return;
    if(op==0){
        if(!i)nav_open(GO_ELAPSED);
        else if(i==STORE_TINYCC)nav_open(APP_NOTEPAD);
        else if(i==STORE_AUDIO||i==STORE_FILTER)nav_open(GO_SETTINGS+SEC_SOUND);
        else{
            unsigned length=0;
            const unsigned char *sample=store_payload(1,&length);
            if(sample)note_sample(sample,length);
        }
    }else if(op==4){
#ifdef STORE_ONLINE_REFRESH
        STORE_ONLINE_REFRESH();
#endif
    }else store_action(i,op);
    desk.dirty=1;
#else
    (void)i;(void)op;
#endif
}
static void store_click(Bounds b,int x,int y){
    if(contains(store_button(b,0,3),x,y)){store_choose(0,3);return;}
#ifdef STORE_ONLINE_REFRESH
    if(contains(store_button(b,0,4),x,y)){store_choose(0,4);return;}
#endif
    for(int i=0;i<STORE_ROWS;i++)if(hit(x,y,b.x+24,b.y+APP_TOP+STORE_TOP+STORE_ROW*i,b.w-48,STORE_ROW-4)){
        store_selected=i;
        for(int op=0;op<3;op++)if(contains(store_button(b,i,op),x,y))store_choose(i,op);
        break;
    }
}
static void store_key(int key,int mods){
    if(key==HID_ESC){win_action(APP_STORE,WIN_CLOSE);return;}
    if(mods&(KEY_REPEAT|MOD_SHORTCUT))return;
    if(key==HID_UP)store_selected=(store_selected+STORE_ROWS-1)%STORE_ROWS;
    if(key==HID_DOWN||key==HID_TAB)store_selected=(store_selected+1)%STORE_ROWS;
    if(key==HID_ENTER)store_choose(store_selected,0);
    if(key==HID_I)store_choose(store_selected,1);
    if(key==HID_DELETE)store_choose(store_selected,2);
    if(key==HID_R)store_choose(0,3);
#ifdef STORE_ONLINE_REFRESH
    if(key==HID_U)store_choose(0,4);
#endif
}
static int draw_store(Bounds b){
    int x=b.x+24,end=b.x+b.w-24,y=b.y+APP_TOP;
    if(!body_row){
        label(x,y+34,end-225,24,FG,"Apps and drivers");
        Bounds r=store_button(b,0,3);
        button(r.x,r.y,r.w,"Import",1);
#ifdef STORE_ONLINE_REFRESH
        r=store_button(b,0,4);
        button(r.x,r.y,r.w,"Download",1);
#endif
        label(x,y+57,end,15,DESK_DIM,"Signed apps from github.com/" NATIVE_STORE_REPO "   /   Import native.cat from USB or Home");
        if(body_pause(1))return 0;
    }
    for(int i=body_row?body_row-1:0;i<STORE_ROWS;i++){
        int top=y+STORE_TOP+i*STORE_ROW;
        unsigned have=store_view.installed[i],next=store_view.available[i];
        box(x,top,end-x,STORE_ROW-4,i==store_selected?0x232e43:DESK_BAR);
        if(i==store_selected)box(x,top,3,STORE_ROW-4,DESK_ACCENT);
        label(x+16,top+17,end-315,17,FG,store_items[i].title);
        const char *desc=i==STORE_TINYCC?"Compile C in Notepad and build .nx64 files":
                         i==STORE_FILTER?store_view.filter:i==STORE_AUDIO?store_view.profile:
                         i?"C sample for Notepad":"Timer with two independent windows";
        label(x+16,top+34,end-315,15,DESK_DIM,desc?desc:"For matching audio outputs");
        char line[80],*p=line;
        if(i==STORE_TINYCC)append_text(p,have?"Installed    /    Included with Native":"Available offline");
        else{
            if(have)p=number(append_text(p,"Installed v"),have);
            else p=append_text(p,i?"Not installed":"Built in");
            if(next>have)number(append_text(p,"    /    Available v"),next);
        }
        label(x+16,top+50,end-315,15,BLUE,line);
        const char *actions[]={i==STORE_TINYCC?"Notepad":i>=STORE_AUDIO?"Sound":i?"Edit":"Open",
                               i==STORE_FILTER&&store_view.repair?"Repair":have?"Update":"Install","Remove"};
        for(int op=0;op<3;op++){
            Bounds r=store_button(b,i,op);
            if(store_enabled(i,op))button(r.x,r.y,r.w,actions[op],op==1);
            else label(r.x+10,r.y+19,r.x+r.w,16,0x8693a9,actions[op]);
        }
        if(body_pause(i+2))return 0;
    }
    label(x,y+STORE_STATUS,end,16,FG,store_view.status);
#ifdef STORE_ONLINE_REFRESH
    statusbar(b,"Enter   Open   /   I   Install or update   /   Delete   Remove   /   R   Import   /   U   Download");
#else
    statusbar(b,"Enter   Open     /     I   Install or update     /     Delete   Remove     /     R   Import");
#endif
    return 1;
}
