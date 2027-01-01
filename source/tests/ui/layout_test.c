// Independent pointer tests. Gaps must never trigger a neighboring action.
#include "desktop_fixture.h"
static void scroll_checks(void){
    Bounds b=apps[APP_CONSOLE].initial;
    desk.windows[APP_CONSOLE].b=b;
    for(int j=0;j<220;j++)terminal_line("Text");
    Scroll s=app_scroll(APP_CONSOLE);
    assert(s.top==s.limit&&s.limit==96-s.rows);
    terminal_key(HID_PAGE_UP,0);assert(term.scroll==s.rows);
    terminal_key(HID_HOME,MOD_CTRL);assert(term.scroll==s.limit);
    terminal_line("New");assert(!term.scroll);
    terminal_key(HID_L,MOD_CTRL);assert(!app_scroll(APP_CONSOLE).limit);
    desk.windows[APP_FILES].b=b;
    browser.mode=FILE_LIST;browser.count=16;browser.sel=0;
    app_wheel(APP_FILES,-1,b.x+400);assert(browser.offset==3&&!browser.sel);
    file_step(1);assert(browser.offset==1&&browser.sel==1);
    browser.mode=FILE_VIEW;browser.lines=48;
    s=app_scroll(APP_FILES);
    assert(scroll_press(s,APP_FILES,s.track.x,scroll_thumb(s)+1));
    scroll_drag(s,s.track.y+s.track.h+10);assert(browser.offset==s.limit);
    browser.lines=2;
    s=app_scroll(APP_FILES);assert(!s.limit&&!browser.offset);
    assert(!scroll_press(s,APP_FILES,s.track.x,s.track.y));
    browser.mode=FILE_REMOVE;assert(!app_scroll(APP_FILES).position);
    task_view.page=TM_PERFORMANCE;
    assert(!app_scroll(APP_MONITOR).limit);
    desk.windows[APP_MONITOR].b=apps[APP_MONITOR].initial;
    fixture_cpus.count=32;
    assert(app_scroll(APP_MONITOR).limit==28);
    app_key(APP_MONITOR,HID_END,0);assert(monitor_first==28);
    app_wheel(APP_MONITOR,1,0);assert(monitor_first==25);
    fixture_cpus.count=4;assert(!app_scroll(APP_MONITOR).top);
    puts("PASS Files, preview and Console ranges, follow latest, overflow and modal isolation");
}

static void nav_press(const NavPane *pane,Bounds b,int action){
    Bounds r=action==NAV_PATH?nav_field(b):button_rect(b,nav_buttons[action]);
    assert(nav_click(pane,b,r.x+r.w/2,r.y+r.h/2));
}
static void check_navigation(Bounds b){
    for(int i=0;i<2*FILE_HISTORY;i++){
        char path[32];number(append_text(path,"/workspace/dir"),i);
        file_go(path);
    }
    for(int i=0;i<FILE_HISTORY;i++)file_history(-1);
    assert(!files_enabled(NAV_BACK)&&same_text(file_path(),"/workspace/dir8"));
    file_history(1);file_go("/workspace/new/");
    assert(!files_enabled(NAV_NEXT)&&same_text(file_path(),"/workspace/new"));
    file_history(-1);assert(same_text(file_path(),"/workspace/dir9"));

    Bounds field=nav_field(b);
    assert(field.x==b.x+SIDE&&field.w>0&&field.y>b.y+APP_TOP);
    assert(field.y+field.h<b.y+CONTENT_Y);
    for(int i=0;i<NAV_BUTTONS;i++){
        Bounds r=button_rect(b,nav_buttons[i]);
        assert(r.y==field.y&&r.h==field.h);
        assert(i==NAV_ACTION?r.x>field.x+field.w:r.x+r.w<field.x);
        assert(nav_at(b,r.x,r.y)==i);
        assert(nav_at(b,r.x+r.w-1,r.y+r.h-1)==i);
        assert(nav_at(b,r.x+r.w,r.y)==-1);
        assert(nav_at(b,r.x-1,r.y)==-1);
    }
    assert(nav_at(b,field.x+1,field.y+1)==NAV_PATH);
    assert(nav_at(b,field.x+field.w-1,field.y+field.h-1)==NAV_PATH);
    assert(nav_at(b,field.x+field.w,field.y)==-1);
    browser.index=browser.length=0;
    file_go("/");file_go(HOME_PATH);
    nav_press(&files_nav,b,NAV_BACK);
    assert(computer()&&!files_enabled(NAV_BACK)&&!files_enabled(NAV_UP));
    nav_press(&files_nav,b,NAV_UP); // Disabled Up must preserve forward history.
    assert(files_enabled(NAV_NEXT));
    nav_press(&files_nav,b,NAV_NEXT);
    assert(same_text(file_path(),HOME_PATH)&&!files_enabled(NAV_NEXT));
    nav_press(&files_nav,b,NAV_UP);assert(computer());
    browser.count=0;nav_press(&files_nav,b,NAV_ACTION);assert(browser.count==3);
    nav_press(&files_nav,b,NAV_PATH);assert(browser.mode==FILE_PATH);
    file_key(HID_ESC,0);assert(browser.mode==FILE_LIST);
    desk.section=SEC_SYSTEM;desk.last_section=desk.next_section=-1;
    select_section(SEC_DISPLAY);
    nav_press(&settings_nav,b,NAV_BACK);
    assert(desk.section==SEC_SYSTEM&&!settings_enabled(NAV_UP));
    nav_press(&settings_nav,b,NAV_NEXT);assert(desk.section==SEC_DISPLAY);
    nav_press(&settings_nav,b,NAV_UP);assert(desk.section==SEC_SYSTEM);
    assert(!settings_enabled(NAV_PATH));
}
// Exercise the actual row labels and pointer dispatch. A menu's position
// must never be converted into a dialog ID.
static void file_tabs(int file_count,int edit_count,int second){
    key_event(HID_F,MOD_ALT);
    assert(desk.menu==MENU_BAR&&menu_items()==file_count&&menu_entry(file_count-1)->command==ACT_CLOSE);
    key_event(HID_RIGHT,0);
    assert(menu_items()==edit_count&&menu_entry(0)->command==ACT_PATH);
    if(edit_count>1)assert(menu_entry(1)->command==second&&menu_entry(2)->command==ACT_DELETE);
    if(edit_count==4)assert(menu_entry(3)->command==ACT_SHORTCUT);
    key_event(HID_ESC,0);
}
static void context_checks(Bounds b){
    file_tabs(3,4,ACT_RENAME);
    static const int prompts[]={FILE_MKDIR,FILE_RENAME,FILE_REMOVE};
    static const int keys[]={HID_N,HID_E,HID_DELETE};
    static const char *const labels[]={"New folder","Rename","Delete..."};
    for(int i=0;i<3;i++){
        app_click(APP_FILES,b,b.x+SIDE+16,b.y+LIST_Y+4,1);
        assert(desk.menu==MENU_FILE&&same_text(menu_entry(i+1)->text,labels[i]));
        mouse_event((UiInput){.x=desk.menu_x+14,.y=desk.menu_y+18+POPUP_STEP*(i+1),.buttons=1});
        mouse_event((UiInput){0});
        assert(!desk.menu&&browser.mode==prompts[i]);
        Bounds ok=button_rect(window_dialog(b),dialog_buttons[DIALOG_APPLY]);
        app_click(APP_FILES,b,ok.x+4,ok.y+4,1);
        key_event(HID_ENTER,KEY_REPEAT);
        assert(!desk.menu&&browser.mode==prompts[i]);
        key_event(HID_ESC,0);assert(browser.mode==FILE_LIST);
        key_event(keys[i],i==2?0:MOD_CTRL);
        assert(browser.mode==prompts[i]);
        key_event(HID_ESC,0);
        key_event(i?HID_E:HID_F,MOD_ALT);
        assert(desk.menu==MENU_BAR);
        for(int k=0;k<(i?i:1);k++)key_event(HID_DOWN,0);
        key_event(HID_KP_ENTER,0);
        assert(browser.mode==prompts[i]);key_event(HID_ESC,0);
    }
    file_go("/efi");
    file_tabs(2,1,0);
    popup(MENU_FILE,10,10,APP_FILES);
    assert(menu_items()==2&&menu_entry(0)->command==ACT_OPEN&&menu_entry(1)->command==ACT_REFRESH);
    key_event(HID_ESC,0);
    file_go("/usb");
    file_tabs(3,3,ACT_RENAME);
    popup(MENU_FILE,10,10,APP_FILES);assert(menu_items()==5);
    key_event(HID_ESC,0);
    file_go(TRASH_PATH);
    file_tabs(3,3,ACT_SHORTCUT);
    popup(MENU_FILE,10,10,APP_FILES);
    assert(menu_entry(1)->command==ACT_SHORTCUT&&same_text(menu_entry(1)->text,"Move to Home"));
    assert(menu_entry(2)->command==ACT_DELETE);
    key_event(HID_ESC,0);
    file_go("/");popup(MENU_START,2,2,0);
    media++;apps_media_changed();assert(desk.menu==MENU_START);
    key_event(HID_ESC,0);file_go(HOME_PATH);
}
static void check_controls(Bounds b){
    for(int i=0;i<FILE_BUTTONS;i++){
        Bounds r=button_rect(b,file_buttons[i]);
        assert(r.x>=b.x+SIDE && r.x+r.w<=b.x+b.w);
        assert(button_at(b,file_buttons,FILE_BUTTONS,r.x,r.y)==i);
        assert(button_at(b,file_buttons,FILE_BUTTONS,r.x+r.w-1,r.y+r.h-1)==i);
        assert(button_at(b,file_buttons,FILE_BUTTONS,r.x+r.w,r.y)==-1);
        assert(button_at(b,file_buttons,FILE_BUTTONS,r.x,r.y+r.h)==-1);
    }
    check_navigation(b);
    Bounds body=settings_body(b);
    for(int i=0;i<SETTING_ACTIONS;i++){
        Bounds r=button_rect(body,settings_actions[i].bounds);
        assert(r.x>=body.x && r.y>=body.y);
        assert(r.x+r.w<=body.x+body.w && r.y+r.h<=body.y+body.h);
        for(int j=0;j<i;j++)if(settings_actions[i].section==settings_actions[j].section){
            Bounds t=button_rect(body,settings_actions[j].bounds);
            assert(r.x>=t.x+t.w || t.x>=r.x+r.w || r.y>=t.y+t.h || t.y>=r.y+r.h);
        }
    }
    desk.section=SEC_CPU;
    panel.freq_limit=PLATFORM_FREQ_MAX;desk.last_target=2200;
    // Gaps either side of the Max button previously changed the requested speed.
    settings_click(b,body.x+244,body.y+160);
    settings_click(b,body.x+350,body.y+160);
    assert(desk.last_target==2200);
    settings_click(b,body.x+250,body.y+160);
    assert(desk.last_target==PLATFORM_FREQ_MAX);
    settings_click(b,body.x+50,body.y+160);
    assert(desk.last_target==PLATFORM_FREQ_MAX-PLATFORM_FREQ_STEP);
    settings_click(b,body.x+150,body.y+160);
    assert(desk.last_target==PLATFORM_FREQ_MAX);
    for(int i=0;i<SECTIONS;i++){
        Bounds r=side_rect(b,i,SIDE_STEP);
        assert(nav_click(apps[APP_SETTINGS].nav,b,r.x+12,r.y+6));
        assert(desk.section==i);
        assert(side_at(b,r.x,r.y+r.h,SIDE_STEP,SECTIONS)==-1);
    }
    file_go("/workspace");
    desk.windows[APP_FILES].b=b;
    desk.windows[APP_FILES].visible=1;
    focus_app(APP_FILES);
    context_checks(b);
    assert(apps[APP_FILES].nav==&files_nav);
    Bounds tab=menu_tab(app_menus(APP_FILES),b,0);
    app_click(APP_FILES,b,tab.x+4,tab.y+8,0);
    assert(desk.menu==MENU_BAR&&desk.tab==0);
    key_event(HID_DOWN,0);key_event(HID_ENTER,0);
    assert(browser.mode==FILE_MKDIR);
    Bounds dialog=window_dialog(b);
    file_click(b,dialog.x+406,dialog.y+118,0);
    assert(browser.mode==FILE_MKDIR);
    file_click(b,dialog.x+320,dialog.y+118,0);
    assert(browser.mode==FILE_LIST);
    assert(!opened);
    for(int id=0;id<APPS;id++){
        desk.windows[id].b=b;
        const MenuBar *bar=app_menus(id);
        assert(bar&&bar->count);
        for(int i=0;i<bar->count;i++){
            Bounds tab=menu_tab(bar,b,i);
            assert(menu_tab_at(id,tab.x+1,tab.y+1)==i);
            assert(menu_tab_at(id,tab.x+1,tab.y+tab.h)==-1);
            assert(tab.y+tab.h<b.y+APP_TOP);
        }
    }
}
static void check_number(uint64_t n){
    char got[22],want[22];
    memset(got,'!',sizeof got);
    int len=snprintf(want,sizeof want,"%llu",(unsigned long long)n);
    assert(number(got,n)==got+len&&!strcmp(got,want)&&got[len+1]=='!');
}
int main(void){
    for(uint64_t i=1;;i*=10){
        check_number(i-1);check_number(i);check_number(i+1);
        if(i>UINT64_MAX/10)break;
    }
    check_number(UINT64_MAX);
    for(int i=0;i<APPS;i++)desk.order[i]=i;
    desktop_width=1600;desktop_height=900;task_y=867;
    scroll_checks();
    Bounds audio=apps[APP_SETTINGS].initial;
    desk.windows[APP_SETTINGS].b=audio;
    select_section(SEC_WIFI);
    settings_key(HID_ENTER,0);settings_key(HID_ENTER,KEY_REPEAT);assert(scan_requests==1);
    wlan.count=2;settings_key(HID_DOWN,0);assert(wlan.selected==1);
    Bounds wb=settings_body(audio);
    settings_click(audio,wb.x+5,wb.y+50);assert(wlan.selected==0);
    strcpy(wlan.list[0].name,"test");wlan.list[0].rsn_len=1;
    settings_key(HID_ENTER,0);settings_key(HID_A,0);settings_key(HID_ENTER,0);
    assert(wifi_prompt.len==1&&!join_requests);
    settings_key(HID_ESC,0);assert(!wifi_prompt.name[0]&&!wifi_prompt.pass[0]);
    settings_click(audio,wb.x+5,wb.y+50);
    for(int i=0;i<8;i++)settings_key(HID_A,0);
    settings_key(HID_ENTER,0);
    assert(join_requests==1&&!wifi_prompt.name[0]);
    for(unsigned i=0;i<sizeof wifi_prompt.pass;i++)assert(!wifi_prompt.pass[i]);
    wlan.count=32;settings_key(HID_PAGE_DOWN,0);
    assert(wlan.top>0&&wlan.selected==wireless_rows(wb));
    assert(!settings_wheel(audio,-1,wb.x));
    wlan.count=0;wlan.top=0;wlan.selected=0;
    select_section(SEC_MOUSE);
    Bounds speed=level_bar(wb,0);
    assert(!panel.pointer_step);
    settings_click(audio,speed.x+speed.w,speed.y+38);
    assert(desk.drag==DRAG_LEVEL&&panel.pointer_step==3);
    for(int i=3;i>=0;i--){
        mouse_event((UiInput){.x=speed.x+speed.w*i/3,.buttons=1});
        assert(panel.pointer_step==i);
    }
    mouse_event((UiInput){.x=speed.x+speed.w/2});
    assert(panel.pointer_step==2&&!desk.drag);
    for(int i=0;i<4;i++)settings_key(HID_RIGHT,0);
    assert(panel.pointer_step==3);
    for(int i=0;i<4;i++)settings_key(HID_LEFT,0);
    assert(!panel.pointer_step);
    settings_click(audio,speed.x,speed.y+5);
    assert(desk.drag==DRAG_LEVEL);
    select_section(SEC_SYSTEM);
    assert(!desk.drag&&!panel.pointer_step);
    puts("PASS pointer speed click, drag, release, navigation cancel and keyboard limits");
    select_section(SEC_SOUND);
    sound.channels[0].count=2;sound.channels[1].count=1;
    Bounds track=level_bar(settings_body(audio),0);
    settings_click(audio,track.x,track.y+5);
    assert(desk.drag==DRAG_LEVEL&&previews==0);
    mouse_event((UiInput){.x=track.x+track.w/2,.buttons=1});
    assert(sound.channels[0].level==50&&!previews);
    mouse_event((UiInput){.x=track.x+track.w});
    assert(sound.channels[0].level==100&&previews==1&&!desk.drag);
    settings_key(HID_M,0);settings_key(HID_SPACE,0);assert(previews==1);
    settings_key(HID_ENTER,0);assert(sound.channels[0].selected==1);
    settings_key(HID_I,0);settings_key(HID_M,0);assert(!sound.channels[1].muted);
    select_section(SEC_SYSTEM);assert(sound.channels[1].muted);
    puts("PASS slider capture, one release preview, mute, source selection and mic close");
    for(int scale=1;scale<=2;scale++){
        viewport=(Damage){0,0,1200*scale,675*scale};
        char path[PATH_CAP];
        memset(path,'W',PATH_CAP-12);strcpy(path+PATH_CAP-12,"/folder.txt");
        const char *tail=nav_fit(path,300*scale);
        assert(begins(tail,"...")&&strstr(tail,"/folder.txt"));
        int width=0;
        while(*tail)width+=edit_advance(*tail++,px(16));
        assert(width<=300*scale*64);
        strcpy(path,"Computer");assert(same_text(nav_fit(path,300*scale),"Computer"));
    }
    viewport=(Damage){0};
    puts("PASS navigation path fitting at standard and double density");
    check_controls((Bounds){10,51,WIN_MIN_W,WIN_MIN_H});
    check_controls(apps[APP_SETTINGS].initial);
    check_controls((Bounds){0,0,2560,1406});
    puts("PASS named file commands across context menus, menu bar and keyboard, modal guards and mount changes");
    puts("PASS shared control bounds, inactive gaps, toolbar, sidebar and modal dispatch");
}
