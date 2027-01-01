// While a driver owns the foreground stack, consume only the safe prefix
// of the input queue. Every accepted event still uses the standard handler.
// A rejected action stays at the head until its owner can run it normally.
static int local_launch(int to){
    return to==APP_MONITOR||to==APP_CONSOLE||to==APP_NOTEPAD||to==APP_SETTINGS||
           to==GO_DESKTOP||(to==APP_FILES&&desk.windows[APP_FILES].visible);
}
static int local_choice(int row){
    if((unsigned)row>=(unsigned)menu_items())return 0;
    int cmd=menu_entry(row)->command;
    if(desk.menu==MENU_START)return local_launch(cmd);
    if(desk.menu==MENU_WINDOW)return cmd!=WIN_CLOSE||desk.owner!=APP_SETTINGS;
    if(desk.menu==MENU_BAR&&active_popup.choose==note_command){
        if(cmd<ACT_CTRL)return cmd==NOTE_CMD_DELETE||cmd==NOTE_CMD_HELP;
        int key=cmd-ACT_CTRL;
        return key==HID_X||key==HID_C||key==HID_V||key==HID_A||key==HID_EQUAL||key==HID_MINUS||key==HID_0;
    }
    return 0;
}
static int local_key(int k,int mods){
    if(desk.drag==DRAG_LEVEL||desk.drag==DRAG_MONITOR)return 0;
    if(power_dialog.request)return k==HID_ESC||k==HID_TAB||k==HID_LEFT||k==HID_RIGHT;
    if(k==HID_LEFT_GUI||k==HID_RIGHT_GUI||k==HID_MENU||(k==HID_ESC&&(mods&MOD_CTRL)))return 1;
    if(desk.dispatching||sound.listening)return desk.menu&&k==HID_ESC;
    if(k==HID_CAPS_LOCK||k==HID_NUM_LOCK||k==HID_SCROLL_LOCK||k==HID_F11)return 0;
    if(mods&MOD_GUI)return k==HID_D||k==HID_UP||k==HID_DOWN||k==HID_R;
    if((mods&MOD_ALT)&&k==HID_TAB)return 1;
    int id=foreground(),enter=k==HID_ENTER||k==HID_KP_ENTER;
    if(((mods&MOD_ALT)&&k==HID_F4)||((mods&MOD_CTRL)&&k==HID_W))return id!=APP_SETTINGS;
    if(desk.menu){
        if(enter)return !(mods&MOD_SHORTCUT)&&local_choice(desk.item);
        if(desk.menu!=MENU_BAR||!(mods&MOD_CTRL))return 1;
    }
    if(id==APP_NOTEPAD&&k==HID_F5)return 0;
    if(k>=HID_F1&&k<=HID_F12)
        return k==HID_F1||k==HID_F3||k==HID_F4||k==HID_F5||k==HID_F7||k>=HID_F9;
    if(id<0)return (!enter&&k!=HID_SPACE)||(desk.icon>APP_FILES&&desk.icon<DESKTOP_ICONS);
    if(id==APP_CONSOLE)return !enter;
    if(id==APP_NOTEPAD)
        return !(mods&MOD_CTRL&&(k==HID_O||k==HID_S))&&!(enter&&pad.prompt==NOTE_SAVE);
    if(id==APP_FILES){
        if(browser.mode!=FILE_LIST)return !enter;
        if(k==HID_UP)return !(mods&MOD_ALT)&&(browser.sel||!browser.page);
        if(k==HID_DOWN)return browser.sel+1<browser.count||!browser.more;
        return k==HID_HOME||k==HID_END||k==HID_ESC;
    }
    return id==APP_MONITOR&&!enter&&k!=HID_DELETE&&k!=HID_KP_DOT;
}
static int local_mouse(UiInput e){
    int edge=e.buttons&~desk.buttons,x=e.x,y=e.y;
    if(desk.drag==DRAG_LEVEL||desk.drag==DRAG_MONITOR)return 0;
    if(!edge&&!e.wheel)return !desk.dispatching||!desk.drag;
    if(desk.dispatching||sound.listening||power_dialog.request)return 0;
    if(desk.menu){
        int row=popup_at(x,y);
        return !(edge&1)||row<0||local_choice(row);
    }
    if(edge&24)return 0; // File history buttons.
    Bounds primary=desktop_area();
    if(!e.wheel&&on_bar(x,y,primary)){
        x-=primary.x;
        if(x<TASK_START_END)return 1;
        return x<TASK_APPS_END&&local_launch(task_app(x));
    }
    int id=window_at(x,y);
    if(id>=0){
        Bounds b=desk.windows[id].b;
        if(e.wheel)return id!=APP_SETTINGS;
        if(y<b.y+TITLE_H)return id!=APP_SETTINGS||x<b.x+b.w-44;
        if(edge&2)return 1;
        if(y<b.y+APP_TOP&&!app_modal(id))return 1;
        return id==APP_CONSOLE||(id==APP_NOTEPAD&&!pad.prompt);
    }
    if(edge&2)return 1;
    int i=icon_at(primary,x,y);
    return i<0||(i>APP_FILES&&i<DESKTOP_ICONS);
}
static int local_input(UiInput e){
    return e.key?local_key(e.key,e.mods):local_mouse(e);
}
