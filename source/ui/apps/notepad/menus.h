enum {
    NOTE_CMD_SAVE_AS,NOTE_CMD_EXIT,NOTE_CMD_DELETE,NOTE_CMD_HELP,NOTE_CMD_ABOUT,
    NOTE_CMD_RUN,NOTE_CMD_GUIDE,NOTE_CMD_TINY,NOTE_CMD_X64,NOTE_CMD_BUILD
};
static const MenuEntry note_file_menu[]={
    {"New","Ctrl+N",ACT_CTRL+HID_N},{"Open...","Ctrl+O",ACT_CTRL+HID_O},
    {"Save","Ctrl+S",ACT_CTRL+HID_S},{"Save As...","Ctrl+Shift+S",NOTE_CMD_SAVE_AS},
    {"Exit","Alt+F4",NOTE_CMD_EXIT}
};
static const MenuEntry note_edit_menu[]={
    {"Cut","Ctrl+X",ACT_CTRL+HID_X},{"Copy","Ctrl+C",ACT_CTRL+HID_C},
    {"Paste","Ctrl+V",ACT_CTRL+HID_V},{"Delete","Del",NOTE_CMD_DELETE},
    {"Select All","Ctrl+A",ACT_CTRL+HID_A}
};
static const MenuEntry note_view_menu[]={
    {"Zoom In","Ctrl++",ACT_CTRL+HID_EQUAL},{"Zoom Out","Ctrl+-",ACT_CTRL+HID_MINUS},
    {"Reset Zoom","Ctrl+0",ACT_CTRL+HID_0}
};
static const MenuEntry note_run_menu[]={
    {"Run C subset","F5",NOTE_CMD_RUN},
#ifdef NATIVE_TINYCC
    {"Run with TinyCC","",NOTE_CMD_TINY},
#ifdef NATIVE_X64_HOST
    {"Run x86-64","",NOTE_CMD_X64},
#endif
    {"Build .nx64...","",NOTE_CMD_BUILD},
#endif
    {"Supported C syntax","",NOTE_CMD_GUIDE}
};
static const MenuEntry note_help_menu[]={
    {"Keyboard Shortcuts","",NOTE_CMD_HELP},{"About Native","",NOTE_CMD_ABOUT}
};
static const MenuGroup note_groups[]={
    MENU_GROUP("File",HID_F,49,note_file_menu),MENU_GROUP("Edit",HID_E,54,note_edit_menu),
    MENU_GROUP("View",HID_V,60,note_view_menu),MENU_GROUP("Run",HID_R,54,note_run_menu),
    MENU_GROUP("Help",HID_H,58,note_help_menu)
};
static void note_command(int command){
    if(command>=ACT_CTRL){note_key(command-ACT_CTRL,MOD_CTRL);return;}
#ifdef NATIVE_STORE_COMPILER_H
    if(!tiny_installed&&(command==NOTE_CMD_TINY||command==NOTE_CMD_X64||command==NOTE_CMD_BUILD)){
        note_status("Install TinyCC from Store.");
        return;
    }
#endif
    switch(command){
    case NOTE_CMD_SAVE_AS:note_write(1);break;
    case NOTE_CMD_DELETE:note_key(HID_DELETE,0);break;
    case NOTE_CMD_EXIT:win_action(APP_NOTEPAD,WIN_CLOSE);break;
    case NOTE_CMD_RUN:note_run();break;
#ifdef NATIVE_TINYCC
    case NOTE_CMD_TINY:note_tiny_run(NOTE_RV64);break;
#ifdef NATIVE_X64_HOST
    case NOTE_CMD_X64:note_tiny_run(NOTE_X64);break;
#endif
    case NOTE_CMD_BUILD:note_save_prompt(1);break;
#endif
    case NOTE_CMD_GUIDE:pad.prompt=NOTE_C_GUIDE;break;
    case NOTE_CMD_HELP:pad.prompt=NOTE_HELP;break;
    case NOTE_CMD_ABOUT:nav_open(GO_SETTINGS+SEC_ABOUT);break;
    }
}
static const MenuBar note_menus=MENU_MODEL(note_groups,note_command);
static const char *note_title(char *title){
    const char *name=*pad.path?pad.path:"Untitled";
    for(const char *s=name;*s;s++)if(*s=='/')name=s+1;
    char *p=title;
    if(pad.dirty)*p++='*';
    unsigned len=str_count(name);
    if(len>45){p=append_text(p,"...");name+=len-42;}
    append_text(append_text(p,name)," - Notepad");
    return title;
}
