// Stable IDs and launcher shortcuts live in catalog.h. All per-window
// presentation and event bindings live here, indexed by that same ID.
static const WindowView apps[APPS]={
    [APP_FILES]={
        .name="Files",.color=0xffaf3c,.initial={176,100,744,504},
        .menus=&files_menus,.popup=file_popup,.nav=&files_nav,.body=draw_files,
        .title=files_title,.modal=files_modal,.key=file_key,.click=files_press,
        .context=files_context,.scroll=file_scroll,.close=files_close
    },
    [APP_CONSOLE]={
        .name="Console",.color=0x79b5ff,.initial={352,264,856,512},
        .menus=&console_menus,.body=draw_terminal,.key=terminal_key,
        .scroll=console_scroll,.close=terminal_close
    },
    [APP_MONITOR]={
        .name="Task Manager",.color=0x43ddba,.initial={-1,-1,996,552},
        .menus=&system_menus,.body=draw_monitor,.scroll=monitor_scroll,.key=monitor_key,.click=monitor_click
    },
    [APP_SETTINGS]={
        .name="Settings",.color=0xb8a0ff,.initial={150,75,884,526},
        .menus=&system_menus,.nav=&settings_nav,.body=draw_settings,.key=settings_key,
        .click=settings_click,.scroll=settings_scroll,.wheel=settings_wheel,.close=settings_close
    },
    [APP_NOTEPAD]={
        .name="Notepad",.color=0x86cff8,.initial={305,156,806,532},
        .menus=&note_menus,.body=draw_note,.title=note_title,.modal=note_modal,
        .key=note_key,.click=note_click,.scroll=note_scroll,.close=note_close
    },
    [APP_STORE]={
        .name="Store",.color=0xf8aa76,.initial={254,112,828,504},
        .menus=&utility_menus,.body=draw_store,.key=store_key,.click=store_click
    },
    [APP_ELAPSED]={
        .name="Elapsed",.color=0x55d6c2,.initial={342,196,422,254},
        .menus=&utility_menus,.body=draw_elapsed_first
    },
    [APP_ELAPSED2]={
        .name="Elapsed 2",.color=0x81b9ff,.initial={792,270,422,254},
        .menus=&utility_menus,.body=draw_elapsed_second
    },
    [APP_SANDBOX]={
        .name="Local app",.color=0x88dbff,.initial={368,152,734,472},
        .menus=&utility_menus,.body=draw_sandbox,.title=sandbox_title,
#ifdef NATIVE_TIMER_H
        .key=sandbox_key,.close=sandbox_close
#endif
    }
};
static void apps_start(void){
    terminal_line("Native " NATIVE_VERSION "   /   Local console");
    terminal_line("Type help for commands.");
}
static void apps_media_changed(void){
    if(shown(APP_SETTINGS))device_sync();
    refresh_desktop();note_check();
    if(browser.media!=(unsigned)ui_media()&&ws_idle()){
        browser.media=ui_media();ui_metrics();desk.dirty=1;
        if(desk.windows[APP_FILES].visible){
            int m=mount_id(file_path());
            if(m>=2||computer()){
                if(desk.owner==APP_FILES&&desk.menu!=MENU_START&&desk.menu!=MENU_DESK)desk.menu=MENU_NONE;
                file_go("/");
                return;
            }
        }
        refresh_devices();
    }
}
static void apps_after_input(void){
    about_tick();
    if(desk.key_test){
        if(foreground()!=APP_SETTINGS||desk.section!=SEC_USB)desk.key_test=0;
        else if(ui_keys(desk.held_keys))desk.dirty=1;
    }
}
