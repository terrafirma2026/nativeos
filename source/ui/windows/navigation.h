// One entry point for launch, explicit destinations and restore. A taskbar
// or Alt+Tab restore preserves the current document, path and dialog.
static void nav_open(int to){
    if(to==GO_DESKTOP){conceal();return;}
    if(to==GO_ELAPSED){
        // Prefer a free slot. Once both are live restore the older window.
        to=APP_ELAPSED;
        if(desk.windows[to].visible){
            if(!desk.windows[APP_ELAPSED2].visible)to=APP_ELAPSED2;
            else for(int i=0;i<APPS;i++)if(timer_window(desk.order[i])){to=desk.order[i];break;}
        }
    }
    const char *path=NULL;
    int id=to,section=-1;
    if(to==GO_HOME||to==GO_COMPUTER||to==GO_DESKTOP_DIR){
        id=APP_FILES;
        path=to==GO_COMPUTER?"/":to==GO_DESKTOP_DIR?DESKTOP_PATH:HOME_PATH;
    }else if(to>=GO_SETTINGS&&to<GO_SETTINGS+SECTIONS){
        section=to-GO_SETTINGS;id=APP_SETTINGS;
    }
    if(id<0||id>=APPS)return;
    Window *w=desk.windows+id;
#ifdef NATIVE_ELAPSED_HOST_H
    if(!w->visible&&timer_window(id))elapsed_open(id-APP_ELAPSED);
#endif
    if(!w->visible&&id==APP_FILES&&!path)path=HOME_PATH;
    if(!w->visible)life_start(tasks+id);
    w->visible=1;w->minimized=0;
    focus_app(id);
    if(path){
        if(under_path(path,HOME_PATH))file_devices[0]=drive_view(0);
        file_go(!file_devices[0].mounted&&under_path(path,HOME_PATH)?"/":path);
    }
    if(section>=0)select_section(section);
    if(id==APP_SETTINGS&&!desk.borrowed){device_sync();ui_metrics();}
    desk.dirty=1;
}
// Stable wire IDs are independent of launcher order and menu labels.
static void nav_request(int request){
    static const int routes[]={-1,GO_HOME,APP_CONSOLE,APP_MONITOR,GO_SETTINGS+SEC_SYSTEM,
                               GO_DESKTOP,GO_SETTINGS+SEC_ABOUT,GO_COMPUTER,APP_NOTEPAD,
                               GO_SETTINGS+SEC_DEVICES,GO_SETTINGS+SEC_SOUND,GO_SETTINGS+SEC_WIFI,
                               GO_SETTINGS+SEC_DISPLAY,GO_SETTINGS+SEC_BLUETOOTH};
    if(request==5&&foreground()<0){desk.menu=0;return;}
    if(request>0&&(unsigned)request<sizeof routes/sizeof routes[0])nav_open(routes[request]);
}
static int nav_shortcut(int key){
    if(key==HID_F6){nav_open(GO_SETTINGS+SEC_SYSTEM);return 1;}
    for(int i=0;key&&i<LAUNCHERS;i++)if(key==launchers[i].key){nav_open(launchers[i].row.command);return 1;}
    return 0;
}
