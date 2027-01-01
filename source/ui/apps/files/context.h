// No mutation commands in a read-only folder. The filesystem checks
// access and revision again when a dialog is confirmed.
static Popup file_popup(int menu,Popup model){
    static const MenuEntry empty[]={ITEM("Refresh",ACT_REFRESH)};
    static const MenuEntry drive[]={ITEM("Open",ACT_OPEN),ITEM("Refresh",ACT_REFRESH)};
    static const MenuEntry folder_menu[]={
        ITEM("Refresh",ACT_REFRESH),ITEM("New folder",ACT_CREATE),ITEM("Up",ACT_UP)
    };
    static const MenuEntry readonly_folder[]={ITEM("Refresh",ACT_REFRESH),ITEM("Up",ACT_UP)};
    static const MenuEntry trash[]={
        ITEM("Open",ACT_OPEN),ITEM("Move to Home",ACT_SHORTCUT),ITEM("Delete...",ACT_DELETE),
        ITEM("Refresh",ACT_REFRESH)
    };
    static const MenuEntry actions[]={
        ITEM("Open",ACT_OPEN),ITEM("New folder",ACT_CREATE),ITEM("Rename",ACT_RENAME),
        ITEM("Delete...",ACT_DELETE),ITEM("Refresh",ACT_REFRESH),ITEM("Desktop shortcut",ACT_SHORTCUT)
    };
    if(menu==MENU_EMPTY)return POPUP(empty,file_command);
    if(menu==MENU_DRIVE)return POPUP(drive,file_command);
    int kind=files_context_kind();
    // Bind only the rows when the popup opens. The tabs never change.
    // Both Edit and the context menu end in a Home-only shortcut.
    if(menu==MENU_FOLDER)return kind==FILES_BROWSE?POPUP(readonly_folder,file_command):POPUP(folder_menu,file_command);
    if(menu==MENU_FILE){
        if(kind==FILES_BROWSE)return POPUP(drive,file_command);
        if(kind==FILES_TRASH)return POPUP(trash,file_command);
        model=POPUP(actions,file_command);
    }else if(menu==MENU_BAR){
        if(model.rows==browser_file&&kind==FILES_BROWSE)return POPUP(drive_file,model.choose);
        if(model.rows!=browser_edit)return model;
        if(kind==FILES_TRASH)return POPUP(trash_edit,model.choose);
        if(kind==FILES_BROWSE)model.count=1; // Edit Path only
    }else return model;
    if(kind==FILES_EXTERNAL)model.count--;
    return model;
}
