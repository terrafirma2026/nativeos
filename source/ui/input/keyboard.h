// Return zero when a key did not invalidate the scene.
static int key_event(int key,int mods){
    if(key==HID_KP_ENTER)key=HID_ENTER;
    if(power_dialog.request){power_key(key,mods);return 1;}
    int id=foreground();
    if(key==HID_F11){
        desk.key_test=!desk.key_test;desk.held_keys[0]=0;
        if(desk.key_test)nav_open(GO_SETTINGS+SEC_USB);
        return 1;
    }
    if(key==HID_CAPS_LOCK||key==HID_SCROLL_LOCK||key==HID_NUM_LOCK){
        desk.locks^=key==HID_CAPS_LOCK?LOCK_CAPS:key==HID_SCROLL_LOCK?LOCK_SCROLL:LOCK_NUM;
        ui_locks(desk.locks);return 1;
    }
    if(desk.key_test)return 1;
    if(key>=HID_KP_1&&key<=HID_KP_DOT&&(!(desk.locks&LOCK_NUM)!=!!(mods&MOD_SHIFT))){
        static const unsigned char navigation[]={
            HID_END,HID_DOWN,HID_PAGE_DOWN,HID_LEFT,0,HID_RIGHT,HID_HOME,HID_UP,
            HID_PAGE_UP,HID_INSERT,HID_DELETE
        };
        key=navigation[key-HID_KP_1];mods&=~MOD_SHIFT;
        if(!key)return 0;
    }
    if((mods&KEY_REPEAT)&&desk.menu&&key!=HID_DOWN&&key!=HID_UP)return 0;
    if(key==HID_ESC&&(mods&MOD_CTRL)&&(mods&MOD_SHIFT)){
        task_view.page=TM_PROCESSES;nav_open(APP_MONITOR);return 1;
    }
    if(key==HID_LEFT_GUI||key==HID_RIGHT_GUI||key==HID_MENU||((mods&MOD_CTRL)&&key==HID_ESC)){
        if(desk.menu==MENU_START)desk.menu=0;
        else popup(MENU_START,7,task_y,0);
        return 1;
    }
    if(mods&MOD_GUI){
        if(key==HID_D)conceal();
        if(key==HID_E)nav_open(GO_COMPUTER);
        if(key==HID_I)nav_open(GO_SETTINGS+SEC_SYSTEM);
        if(key==HID_R)nav_open(APP_CONSOLE);
        if(id>=0&&key==HID_UP&&!desk.windows[id].full)win_action(id,WIN_MAXIMIZE);
        if(id>=0&&key==HID_DOWN)win_action(id,desk.windows[id].full?WIN_MAXIMIZE:WIN_MINIMIZE);
        return 1;
    }
    if((!desk.menu||desk.menu==MENU_BAR)&&menu_tab_key(id,key,mods))return 1;
    if(desk.menu==MENU_BAR&&((mods&MOD_CTRL)||((mods&MOD_ALT)&&(key==HID_F4||key==HID_TAB))))desk.menu=0;
    if(desk.menu){
        if(key==HID_ESC)desk.menu=0;
        else cycle_row(&desk.item,menu_items(),key,mods);
        if(key==HID_ENTER)menu_choose();
        return 1;
    }
    if(key==HID_F1){panel.identify=1;return 1;}
    if(key==HID_ESC&&panel.identify){panel.identify=0;return 1;}
    if((mods&MOD_ALT)&&key==HID_TAB){cycle_windows();return 1;}
    if((mods&MOD_ALT)&&key==HID_F4){if(id>=0)win_action(id,WIN_CLOSE);return 1;}
    if((mods&MOD_ALT)&&key==HID_SPACE&&id>=0){
        Bounds b=desk.windows[id].b;popup(MENU_WINDOW,b.x,b.y+TITLE_H,id);return 1;
    }
    if((mods&MOD_CTRL)&&key==HID_W&&id>=0){win_action(id,WIN_CLOSE);return 1;}
    if((mods&MOD_ALT)&&(id<0||!apps[id].nav))return 1;
    if(id==APP_NOTEPAD&&key==HID_F5&&!(mods&(MOD_CTRL|MOD_SHIFT|MOD_ALT))){
        if(!(mods&KEY_REPEAT))note_run();
        return 1;
    }
    if(nav_shortcut(key))return 1;
    if(id<0){
        int old=desk.icon;
        cycle_row(&desk.icon,desktop_entries(),key==HID_LEFT?HID_UP:key==HID_RIGHT?HID_DOWN:key,mods);
        if((key==HID_ENTER||key==HID_SPACE)&&desk.icon>=0){
            desktop_open(desk.icon);return 1;
        }
        if(key==HID_ESC)desk.icon=-1;
        return old!=desk.icon;
    }
    if(key==HID_F10){win_action(id,WIN_MAXIMIZE);return 1;}
    if(key==HID_F9){win_action(id,WIN_MINIMIZE);return 1;}
    app_key(id,key,mods);return 1;
}
