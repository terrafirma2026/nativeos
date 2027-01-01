// Local power requests require a separate, deliberate confirmation. Use
// the same platform shutdown paths as the console after closing USB media.
enum { POWER_NONE,POWER_RESTART,POWER_OFF };
static struct {int request,apply;const char *error;} power_dialog;
static const char *ui_power(int off);
static Bounds power_bounds(void){
    return window_dialog(desktop_area());
}
static void power_prompt(int action){
    desk.menu=desk.drag=0;
    power_dialog.request=action;power_dialog.apply=0;power_dialog.error=NULL;
}
extern int ws_all_idle(void);
static void power_confirm(void){
    int request=power_dialog.request;
    if(!power_dialog.apply||power_dialog.error){power_prompt(POWER_NONE);return;}
    if(pad.dirty){
        power_prompt(POWER_NONE);nav_open(APP_NOTEPAD);return;
    }
    power_dialog.apply=0;
    if(!ws_all_idle())power_dialog.error="A file transfer is active. Try again when it finishes.";
    else power_dialog.error=ui_power(request==POWER_OFF);
    if(!power_dialog.error)power_prompt(POWER_NONE);
}
static void power_key(int key,int mods){
    if(mods&KEY_REPEAT)return;
    if(key==HID_ESC||key==HID_LEFT_GUI||key==HID_RIGHT_GUI)power_prompt(POWER_NONE);
    else if(key==HID_ENTER||key==HID_SPACE)power_confirm();
    else if(!power_dialog.error){
        if(key==HID_TAB)power_dialog.apply^=1;
        if(key==HID_LEFT||key==HID_RIGHT)power_dialog.apply=key==HID_RIGHT;
    }
}
static void power_click(int x,int y){
    int choice=button_at(power_bounds(),dialog_buttons,DIALOG_BUTTONS,x,y);
    if(choice<0||(power_dialog.error&&choice==DIALOG_APPLY))return;
    power_dialog.apply=choice==DIALOG_APPLY;power_confirm();
}
static void power_draw(void){
    if(!power_dialog.request)return;
    Bounds d=power_bounds();
    int off=power_dialog.request==POWER_OFF,x=d.x,y=d.y;
    const char *err=power_dialog.error;
    begin_layer();
    box(x-2,y-2,d.w+4,d.h+4,0x647294);box(x,y,d.w,d.h,DESK_BAR);
    box(x,y,d.w,42,0x272942);
    label(x+18,y+29,x+d.w-10,19,FG,err?"Power":off?"Shut down this computer?":"Restart this computer?");
    const char *message=pad.dirty?"Save or discard your changes in Notepad first.":
        off?"Close Native and turn off the computer.":"Close Native and return to the boot menu.";
    label(x+18,y+78,x+d.w-12,17,err||pad.dirty?WARM:FG,err?err:message);
    paint_button(d,dialog_buttons[DIALOG_CANCEL],err?"OK":"Cancel",!power_dialog.apply);
    if(!err)paint_button(d,dialog_buttons[DIALOG_APPLY],pad.dirty?"Notepad":off?"Shut down":"Restart",power_dialog.apply);
}
