// Each app supplies menu data. No app draws a menu or tests a menu hit.
static void window_command(int cmd){
    int id=foreground();
    if(id<0)return;
    if(cmd<ACT_CLOSE){nav_open(cmd);return;}
    if(cmd==ACT_CLOSE){win_action(id,WIN_CLOSE);return;}
    if(id==APP_CONSOLE&&cmd>=ACT_CTRL)terminal_key(cmd-ACT_CTRL,MOD_CTRL);
    if(id==APP_FILES)file_command(cmd);
}
static const MenuEntry simple_file[]={{"Close","Ctrl+W",ACT_CLOSE}};
static const MenuEntry common_help[]={{"About Native","",GO_SETTINGS+SEC_ABOUT}};
static const MenuEntry browser_file[]={
    {"Open","Enter",ACT_OPEN},{"New Folder...","Ctrl+N",ACT_CREATE},{"Close","Ctrl+W",ACT_CLOSE}
};
static const MenuEntry drive_file[]={
    {"Open","Enter",ACT_OPEN},{"Close","Ctrl+W",ACT_CLOSE}
};
static const MenuEntry browser_edit[]={
    {"Edit Path...","Ctrl+L",ACT_PATH},{"Rename...","Ctrl+E",ACT_RENAME},
    {"Delete...","Del",ACT_DELETE},{"Desktop Shortcut","",ACT_SHORTCUT}
};
static const MenuEntry trash_edit[]={
    {"Edit Path...","Ctrl+L",ACT_PATH},{"Move to Home","",ACT_SHORTCUT},{"Delete...","Del",ACT_DELETE}
};
static const MenuEntry browser_view[]={
    {"Home","F2",GO_HOME},{"Computer","F8",GO_COMPUTER},{"Back","Alt+Left",ACT_BACK},
    {"Forward","Alt+Right",ACT_FORWARD},{"Up","Alt+Up",ACT_UP},{"Refresh","Ctrl+R",ACT_REFRESH}
};
static const MenuEntry system_view[]={
    {"System","F6",GO_SETTINGS+SEC_SYSTEM},{"Display","",GO_SETTINGS+SEC_DISPLAY},
    {"Network","",GO_SETTINGS+SEC_NETWORK},{"Storage","",GO_SETTINGS+SEC_STORAGE},
    {"Processor","",GO_SETTINGS+SEC_CPU},{"USB","",GO_SETTINGS+SEC_USB},{"Mouse","",GO_SETTINGS+SEC_MOUSE},
    {"Device Manager","",GO_SETTINGS+SEC_DEVICES},{"Task Manager","F4",APP_MONITOR}
};
static const MenuEntry console_edit[]={
    {"Copy","Ctrl+C",ACT_CTRL+HID_C},{"Paste","Ctrl+V",ACT_CTRL+HID_V},
    {"Select All","Ctrl+A",ACT_CTRL+HID_A},{"Clear","Ctrl+L",ACT_CTRL+HID_L}
};
static const MenuEntry app_view[]={
    {"Home","F2",GO_HOME},{"Computer","F8",GO_COMPUTER},{"Task Manager","F4",APP_MONITOR},
    {"Settings","F5",APP_SETTINGS},{"Notepad","F7",APP_NOTEPAD}
};
#define FILE_GROUP(a) MENU_GROUP("File",HID_F,49,a)
#define EDIT_GROUP(a) MENU_GROUP("Edit",HID_E,54,a)
#define VIEW_GROUP(a) MENU_GROUP("View",HID_V,60,a)
#define HELP_GROUP MENU_GROUP("Help",HID_H,58,common_help)
static const MenuGroup file_groups[]={FILE_GROUP(browser_file),EDIT_GROUP(browser_edit),VIEW_GROUP(browser_view),HELP_GROUP};
static const MenuGroup settings_groups[]={FILE_GROUP(simple_file),VIEW_GROUP(system_view),HELP_GROUP};
static const MenuGroup console_groups[]={FILE_GROUP(simple_file),EDIT_GROUP(console_edit),VIEW_GROUP(app_view),HELP_GROUP};
#undef HELP_GROUP
#undef VIEW_GROUP
#undef EDIT_GROUP
#undef FILE_GROUP
static const MenuBar files_menus=MENU_MODEL(file_groups,window_command);
static const MenuBar system_menus=MENU_MODEL(settings_groups,window_command);
static const MenuBar console_menus=MENU_MODEL(console_groups,window_command);
enum { FILES_BROWSE, FILES_HOME, FILES_EXTERNAL, FILES_TRASH };
static int files_context_kind(void){
    if(computer()||!data_folder()||browser.mode!=FILE_LIST)return FILES_BROWSE;
    if(same_text(file_path(),TRASH_PATH))return FILES_TRASH;
    return under_path(file_path(),HOME_PATH)?FILES_HOME:FILES_EXTERNAL;
}
#define POPUP(rows,fn) (Popup){rows,sizeof(rows)/sizeof(rows[0]),fn}
#define ITEM(text,cmd) {text,"",cmd}
#include "files/context.h"
