// Standard windows, host-owned snapshots. A body can pause after the
// heading without changing its time or version until the next frame.
static const MenuGroup utility_groups[]={
    MENU_GROUP("File",HID_F,49,simple_file),MENU_GROUP("Help",HID_H,58,common_help)
};
static const MenuBar utility_menus=MENU_MODEL(utility_groups,window_command);
static int draw_elapsed(Bounds b,unsigned slot){
    int x=b.x+28,end=b.x+b.w-28,y=b.y+APP_TOP+(b.h-APP_TOP-30)/2;
    unsigned color=apps[APP_ELAPSED+slot].color;
    if(!body_row){
        label(x,y-24,end,17,DESK_DIM,"Time since launch");
        if(body_pause(1))return 0;
    }
    const char *text="",*origin="Built in";
#ifdef NATIVE_ELAPSED_HOST_H
    const ElapsedLabel *view=elapsed.frame+slot;
    text=view->text;
    if(view->version)origin=view->version==1?"Installed   /   v1":"Installed   /   v2";
    else if(*text&&(*text<'0'||*text>'9'))origin="Elapsed could not start";
#endif
    statusbar(b,origin);
    begin_layer();
    label(x,y+40,end,str_count(text)>14?22:48,color,text);
    return 1;
}
static int draw_elapsed_first(Bounds b){return draw_elapsed(b,0);}
static int draw_elapsed_second(Bounds b){return draw_elapsed(b,1);}
