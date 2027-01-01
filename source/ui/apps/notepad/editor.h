#include "run.h"
enum { NOTE_TOP=APP_TOP+8,NOTE_STEP=26,NOTE_ROWS=32 };
static int note_size=18;
static void note_zoom(int delta){note_size=delta?clamp_value(note_size+delta,16,22):18;}
static unsigned note_start(unsigned p){while(p&&pad.text[p-1]!='\n')p--;return p;}
static unsigned note_end(unsigned p){while(pad.text[p]&&pad.text[p]!='\n')p++;return p;}
static int note_row(unsigned p){
    int r=0;for(unsigned i=0;i<p&&pad.text[i];i++)r+=pad.text[i]=='\n';return r;
}
static int note_rows(Bounds b){return clamp_value((b.h-NOTE_TOP-32)/NOTE_STEP,1,NOTE_ROWS);}
static Scroll note_scroll(Bounds b){
    if(pad.prompt)return (Scroll){0};
    return scroll_rows(b,b.y+NOTE_TOP,NOTE_STEP,note_rows(b),1+note_row(NOTE_CAP),&pad.offset,0);
}
static void note_write(int save_as){
    if(save_as||!*pad.path)note_save_as();
    else note_save(pad.path);
}
static void note_confirm(void){
    int op=pad.prompt;
    if(op>=NOTE_HELP){pad.prompt=0;return;}
#ifdef NATIVE_TINYCC
    if(op==NOTE_SAVE&&pad.executable){
        if(desk.borrowed)return;
        pad.prompt=0;
        if(!nx64_path(pad.name)){note_status("Choose a new .nx64 file under Home.");return;}
        note_tiny_run(NOTE_BUILD);
        return;
    }
#endif
    if(op==NOTE_SAVE){note_save(pad.name);return;}
    note_reset();
    if(op==NOTE_DISCARD)win_action(APP_NOTEPAD,WIN_CLOSE);
}
static void note_key(int k,int mods){
    int ctrl=mods&MOD_CTRL,shift=mods&MOD_SHIFT;
    if(pad.prompt){
        if(mods&KEY_REPEAT)return;
        if(ctrl&&k==HID_S&&pad.prompt<NOTE_HELP&&pad.prompt!=NOTE_SAVE){pad.prompt=0;note_write(0);return;}
        if(k==HID_ESC){pad.prompt=0;pad.status[0]=0;}
        else if(k==HID_ENTER)note_confirm();
        else if(pad.prompt==NOTE_SAVE)line_edit(&pad.filename,pad.name,PATH_CAP,k,mods);
        return;
    }
    if(k==HID_ESC){win_action(APP_NOTEPAD,WIN_CLOSE);return;}
    if(ctrl&&(k==HID_EQUAL||k==HID_KP_PLUS)){note_zoom(2);return;}
    if(ctrl&&(k==HID_MINUS||k==HID_KP_MINUS)){note_zoom(-2);return;}
    if(ctrl&&k==HID_0){note_zoom(0);return;}
    if(ctrl&&k==HID_N){if(pad.dirty)pad.prompt=NOTE_NEW;else note_reset();return;}
    if(ctrl&&k==HID_O){if(pad.dirty)note_status("Save this document first.");else nav_open(GO_HOME);return;}
    if(ctrl&&k==HID_S){note_write(shift);return;}
    unsigned p=pad.caret.pos;
    if(k==HID_HOME||k==HID_END||k==HID_UP||k==HID_DOWN||k==HID_PAGE_UP||k==HID_PAGE_DOWN){
        if(k==HID_HOME)p=ctrl?0:note_start(p);
        else if(k==HID_END)p=ctrl?str_count(pad.text):note_end(p);
        else{
            int up=k==HID_UP||k==HID_PAGE_UP;
            int n=k==HID_PAGE_UP||k==HID_PAGE_DOWN?note_rows(desk.windows[APP_NOTEPAD].b):1;
            unsigned start=note_start(p),col=p-start;
            while(n--){
                if(up){if(!start)break;start=note_start(start-1);}
                else{unsigned end=note_end(start);if(!pad.text[end])break;start=end+1;}
            }
            unsigned end=note_end(start);
            p=start+col>end?end:start+col;
        }
        pad.caret.pos=p;if(!shift)pad.caret.anchor=p;
    }else{
        unsigned n=str_count(pad.text);
        char old=pad.text[p];
        unsigned length=line_edit(&pad.caret,pad.text,sizeof pad.text,k,mods);
        if(n!=length||old!=pad.text[p]||(!ctrl&&p!=pad.caret.pos&&k!=HID_LEFT&&k!=HID_RIGHT)||
           (ctrl&&k==HID_V)||(shift&&k==HID_INSERT)){
            pad.dirty=1;pad.status[0]=0;
        }
        if(length==NOTE_CAP)note_status("8 KiB limit");
    }
    pad.offset=reveal_row(pad.offset,note_row(pad.caret.pos),note_rows(desk.windows[APP_NOTEPAD].b));
}
static unsigned note_at_row(int row){
    unsigned p=0;
    while(row--){p=note_end(p);if(!pad.text[p])break;p++;}
    return p;
}
static unsigned note_left(unsigned start,unsigned end,Bounds b){
    unsigned p=pad.caret.pos;
    if(p<start||p>end)return start;
    int scale=(dx(b.x+b.w-34)-dx(b.x+17)-5)*64,em=px(note_size),width=0;
    unsigned first=p;
    while(first>start&&p-first<95){
        width+=edit_advance(pad.text[first-1]=='\t'?' ':pad.text[first-1],em);
        if(width>scale)break;
        first--;
    }
    return first;
}
static void note_click(Bounds b,int x,int y){
    if(pad.prompt){
        int action=button_at(window_dialog(b),dialog_buttons,DIALOG_BUTTONS,x,y);
        if(action==DIALOG_CANCEL)pad.prompt=0;
        if(action==DIALOG_APPLY)note_confirm();
        return;
    }
    if(y<b.y+NOTE_TOP||y>=b.y+NOTE_TOP+NOTE_STEP*note_rows(b))return;
    unsigned start=note_at_row(pad.offset+(y-b.y-NOTE_TOP)/NOTE_STEP),end=note_end(start);
    unsigned p=note_left(start,end,b);
    int target=(dx(x)-dx(b.x+17))*64;
    while(p<end){
        int adv=edit_advance(pad.text[p]=='\t'?' ':pad.text[p],px(note_size));
        if(target<adv/2)break;
        target-=adv;p++;
    }
    pad.caret.pos=pad.caret.anchor=p;
}
static int draw_note(Bounds b){
    // Count lines and locate the caret in one pass. Retain one page of
    // starts plus its end, including earlier lines if scroll_rows clamps.
    enum { SLOTS=NOTE_ROWS+1 };
    static struct {unsigned at,last,row,origin;uint16_t start[SLOTS];} scan;
    int rows=note_rows(b);
    if(!body_row){
        begin_layer();
        scan.at=scan.last=scan.row=scan.origin=scan.start[0]=0;
    }
    if(body_row<=1)while(pad.text[scan.at]){
        unsigned i=scan.at++;
        if(pad.text[i]=='\n'){
            scan.last++;
            if(scan.last<=(unsigned)(pad.offset+rows))scan.start[scan.last%SLOTS]=i+1;
            if(i<pad.caret.pos){scan.row=scan.last;scan.origin=i+1;}
        }
        if(!(scan.at&255)&&body_pause(1))return 0;
    }
    Scroll s=pad.prompt?(Scroll){0}:scroll_rows(b,b.y+NOTE_TOP,NOTE_STEP,rows,1+scan.last,&pad.offset,0);
    int active=foreground()==APP_NOTEPAD&&!pad.prompt;
    for(int i=body_row>1?body_row-2:0;i<rows;i++){
        unsigned line=pad.offset+i;
        unsigned start=line<=scan.last?scan.start[line%SLOTS]:scan.at;
        unsigned end=line<scan.last?scan.start[(line+1)%SLOTS]-1u:scan.at;
        unsigned left=note_left(start,end,b);
        char text[97];unsigned n=0;
        while(left+n<end&&n<96){char c=pad.text[left+n];text[n++]=c=='\t'?' ':c;}
        text[n]=0;
        int x=b.x+17,y=b.y+NOTE_TOP+NOTE_STEP*i+18;
        unsigned a=pad.caret.anchor,p=pad.caret.pos;
        int lo=clamp_value((int)(a<p?a:p)-(int)left,0,n);
        int hi=clamp_value((int)(a>p?a:p)-(int)left,0,n);
        int advance=0,pen=dx(x),limit=dx(b.x+b.w-34),em=px(note_size);
        for(int j=0;j<=(int)n;j++){
            int next=dx(x)+(advance+32)/64;
            if(j==lo)pen=next;
            if(j==hi&&hi>lo&&pen<limit)emit_op(pen,dy(y)-em,(next>limit?limit:next)-pen,em+3,FILL,0,display_color(DESK_SEL));
            if(active&&left+j==p&&next<limit)emit_op(next,dy(y)-em,1,em+3,FILL,0,display_color(DESK_ACCENT));
            advance+=edit_advance(text[j],em);
        }
        label(x,y,b.x+b.w-34,note_size,FG,text);
        if(line>=scan.last)break;
        if(body_pause(i+3))return 0;
    }
    scroll_draw(s);
    char pos[60];
    char *v=number(append_text(pos,"Ln "),1+scan.row);
    number(append_text(v,"   Col "),1+pad.caret.pos-scan.origin);
    int warn=pad.conflict&&!pad.prompt;
    label(b.x+15,b.y+b.h-10,b.x+b.w-190,15,warn?WARM:DESK_DIM,warn?"File changed on disk. Use Save as.":*pad.status?pad.status:*pad.path?pad.path:"Plain text");
    label(b.x+b.w-178,b.y+b.h-10,b.x+b.w-20,15,DESK_DIM,pos);
    if(!pad.prompt)return 1;
    begin_layer();
    Bounds d=dialog_frame(b);
    if(pad.prompt==NOTE_C_RESULT||pad.prompt==NOTE_C_GUIDE){
        note_result_dialog(d);return 1;
    }
    if(pad.prompt==NOTE_HELP){
        label(d.x+18,d.y+31,d.x+510,19,FG,"Notepad   /   Keyboard shortcuts");
        label(d.x+18,d.y+61,d.x+510,16,DESK_DIM,"Alt+F   File       Alt+E   Edit       Alt+V   View       Alt+R   Run       Alt+H   Help");
        label(d.x+18,d.y+87,d.x+510,16,DESK_DIM,"Ctrl+N   New       Ctrl+O   Open       Ctrl+S   Save");
        label(d.x+18,d.y+127,d.x+391,16,DESK_DIM,"Ctrl+Shift+S   Save As       Ctrl+W   Close");
        paint_button(d,dialog_buttons[DIALOG_APPLY],"OK",1);return 1;
    }
    int save=pad.prompt==NOTE_SAVE;
    label(d.x+18,d.y+33,d.x+d.w-14,19,FG,save?(pad.executable?"Build new x86-64 file":"Save as"):"Discard unsaved changes?");
    if(save)dialog_field(d,pad.filename,pad.name,1);
    else label(d.x+18,d.y+72,d.x+512,17,DESK_DIM,"Esc to cancel. Ctrl+S saves your document.");
    dialog_actions(d,save?(pad.executable?"Build":"Save"):"Discard",save);
    return 1;
}
static int note_modal(void){return pad.prompt!=0;}
static int note_close(void){
    if(pad.dirty){pad.prompt=NOTE_DISCARD;return 0;}
    note_reset();return 1;
}
