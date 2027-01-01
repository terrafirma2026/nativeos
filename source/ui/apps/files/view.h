#include "computer.h"
enum { PAGE_PREV, PAGE_NEXT, FILE_BUTTONS };
static const Button file_buttons[FILE_BUTTONS]={
    {-201,CONTENT_Y+6,98},{-98,CONTENT_Y+6,75}
};
static int draw_files(Bounds b){
    Scroll scroll=file_scroll(b);
    int x=b.x+SIDE+15,y=b.y+CONTENT_Y,edge=b.x+b.w-18;
    if(!body_row)begin_layer();
    int home=computer();
    if(home){
        if(!drive_rows(b,x,y,edge))return 0;
    }else if(!body_row&&browser.mode==FILE_VIEW){
        label(x,y+28,edge,19,DESK_ACCENT,browser.items[browser.sel].name);
    }else if(!body_row){
        label(x+35,y+25,edge-205,16,DESK_DIM,"Name");
        if(browser.page||browser.more){
            paint_button(b,file_buttons[PAGE_PREV],"Previous",browser.page>0);
            paint_button(b,file_buttons[PAGE_NEXT],"Next",browser.more);
        }else{
            label(edge-194,y+25,edge-120,16,DESK_DIM,"Type");
            label(edge-112,y+25,edge-6,16,DESK_DIM,"Size");
        }
        box(x,y+34,edge-x,1,DESK_EDGE);
    }
    int rows=file_rows();
    for(int j=body_row;!home&&j<rows;j++){
        int idx=j+browser.offset,yy=b.y+LIST_Y+j*32;
        if(browser.mode==FILE_VIEW){
            if(idx>=browser.lines)break;
            label(x,yy+21,edge-10,16,FG,browser.preview[idx]);
            if(body_pause(j+1))return 0;
            continue;
        }
        if(idx>=browser.count)break;
        Item *f=browser.items+idx;
        if(idx==browser.sel)box(x-4,yy,edge-x-4,31,DESK_SEL);
        if(f->dir){box(x+6,yy+8,8,4,0xe59539);box(x+6,yy+11,17,12,apps[APP_FILES].color);}
        else{box(x+8,yy+7,13,17,BLUE);box(x+10,yy+12,9,2,DESK_BAR);}
        char name[54];
        if(copy_text(name,sizeof name,f->name)==name+53&&f->name[53])append_text(name+50,"...");
        label(x+35,yy+21,edge-205,17,FG,name);
        label(edge-194,yy+21,edge-120,15,DESK_DIM,f->dir?"Folder":nx64_name(f->name)?"x86-64":"File");
        if(!f->dir){
            char val[40];
            if(f->size<1024)append_text(number(val,(unsigned)f->size)," B");
            else if(f->size<(1ULL<<20))append_text(number(val,(unsigned)(f->size>>10))," KiB");
            else capacity(val,f->size,f->size<(1ULL<<30));
            label(edge-112,yy+21,edge-6,15,DESK_DIM,val);
        }
        if(body_pause(j+1))return 0;
    }
    scroll_draw(scroll);
    statusbar(b,browser.status);
    if(browser.mode>=FILE_PATH){
        static const char *const prompts[]={"Open folder","New folder","Rename","Delete permanently?",
                                            "Run this x86-64 program in Console?"};
        Bounds dialog=dialog_frame(b);x=dialog.x;y=dialog.y;
        int trash=browser.mode==FILE_REMOVE&&under_path(file_path(),HOME_PATH)&&!under_path(file_path(),TRASH_PATH);
        label(x+20,y+35,x+522,20,FG,trash?"Move to Trash?":prompts[browser.mode-FILE_PATH]);
        dialog_field(dialog,browser.editor,browser.edit,browser.mode<FILE_REMOVE&&!browser.cancel&&foreground()==APP_FILES);
        const char *action=browser.mode==FILE_RUN?"Run":browser.mode==FILE_REMOVE?(trash?"Move":"Delete"):"OK";
        dialog_actions(dialog,action,!browser.cancel);
    }
    return 1;
}

static void file_click(Bounds b,int x,int y,int right){
    int yy=y-b.y;
    if(browser.mode>=FILE_PATH){
        if(right)return;
        int action=button_at(window_dialog(b),dialog_buttons,DIALOG_BUTTONS,x,y);
        if(action==DIALOG_CANCEL)browser.mode=FILE_LIST;
        if(action==DIALOG_APPLY)file_apply();
        return;
    }
    if(browser.mode==FILE_VIEW){if(!right)file_command(ACT_UP);return;}
    int row=yy<LIST_Y?-1:(yy-LIST_Y)/row_height();
    if(row<0||row>=file_rows()||browser.offset+row>=browser.count){
        if(right)popup(computer()?MENU_EMPTY:MENU_FOLDER,x,y,APP_FILES);
        else if(row<0&&!computer()&&(browser.page||browser.more)){
            int page=button_at(b,file_buttons,FILE_BUTTONS,x,y);
            if(page>=0)file_page(page==PAGE_PREV?-1:1);
        }
        return;
    }
    browser.sel=browser.offset+row;
    unsigned long long now=ui_ms();
    desk.last_win=-1;
    if(right){popup(computer()?MENU_DRIVE:MENU_FILE,x,y,APP_FILES);desk.last_row=-1;}
    else if(desk.last_row==browser.sel&&now-desk.last_click<450){
        desk.last_row=-1;file_command(ACT_OPEN);
    }else{desk.last_row=browser.sel;desk.last_click=now;}
}
static void files_press(Bounds b,int x,int y){file_click(b,x,y,0);}
static void files_context(Bounds b,int x,int y){file_click(b,x,y,1);}
static int files_modal(void){return browser.mode>=FILE_PATH;}
static int files_close(void){browser.mode=FILE_LIST;browser.offset=0;return 1;}
static const char *files_title(char *buf){
    (void)buf;
    return computer()?"Computer":apps[APP_FILES].name;
}
