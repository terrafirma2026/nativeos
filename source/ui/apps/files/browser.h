// Resolve files through the same virtual mounts as SSH. Never retain a
// filesystem handle across input events or close a remote client's handles.
extern int ws_idle(void);
extern void ws_save_begin(void),ws_save_end(void);
extern int ws_open(const char*,unsigned,unsigned*);
extern int ws_next(unsigned,char*,unsigned*);
#if __STDC_HOSTED__
extern int ws_page(unsigned,unsigned,int) __attribute__((weak));
#define FILE_CURSOR(h,page,save) (ws_page&&ws_page(h,page,save))
#else
extern int ws_page(unsigned,unsigned,int);
#define FILE_CURSOR(h,page,save) ws_page(h,page,save)
#endif
extern int ws_io(unsigned,int,uint64_t,uint8_t*,unsigned,unsigned*);
extern int ws_close(unsigned);
extern int ws_stat(const char*,unsigned,unsigned*);
extern int ws_change(unsigned,const char*,const char*);
enum { FILE_PAGE=16, PATH_CAP=512, FILE_LINES=48, FILE_HISTORY=8 };
static void file_command(int cmd);
enum { FILE_LIST, FILE_VIEW, FILE_PATH, FILE_MKDIR, FILE_RENAME, FILE_REMOVE, FILE_RUN };
typedef struct {char name[256];uint64_t size;int dir,volume;} Item;
static struct {
    char history[FILE_HISTORY][PATH_CAP],status[100];
    // A prompt replaces the preview. Closing either returns to the listing.
    union {char preview[FILE_LINES][73],edit[PATH_CAP];};
    Item items[FILE_PAGE];
    unsigned first;
    int count,more,page,sel,offset,lines,mode,index,length;
    unsigned media,revision;
    Editor editor;int cancel;
} browser;
// The current directory is a history slot. Back and Forward never copy it.
static char *file_path(void){return browser.history[(browser.first+browser.index)%FILE_HISTORY];}
// Bounded reads can be short. A write must consume the entire buffer.
// Keep open failures distinct for the desktop's recovery messages.
enum { FILE_NO_HANDLE=-2, FILE_IO_ERROR=-1 };
static int file_transfer(const char *path,unsigned flags,void *buffer,unsigned count){
    unsigned h,n=0;
    if(ws_open(path,flags,&h))return FILE_NO_HANDLE;
    int write=(flags&2)!=0;
    int r=ws_io(h,write,0,buffer,count,&n);
    if(ws_close(h)||n>count||(write?r||n!=count:r>1))return FILE_IO_ERROR;
    return (int)n;
}
#include "places.h"
static int file_rows(void){
    return clamp_value((desk.windows[APP_FILES].b.h-LIST_Y-36)/row_height(),1,FILE_PAGE);
}
static Scroll file_scroll(Bounds b){
    if(browser.mode>FILE_VIEW)return (Scroll){0};
    int count=browser.mode==FILE_VIEW?browser.lines:browser.count;
    return scroll_rows(b,b.y+LIST_Y,row_height(),file_rows(),count,&browser.offset,0);
}
static void file_message(const char *s){copy_text(browser.status,sizeof browser.status,s);}
static void file_list(void){
    unsigned h;
    browser.mode=FILE_LIST;browser.count=browser.more=browser.offset=browser.sel=0;
    desk.last_row=-1;
    if(!ws_idle()){file_message("Storage busy. Refresh when the transfer finishes.");return;}
    refresh_devices();browser.media=ui_media();
    browser.revision=ws_revision(mount_id(file_path()));
    if(computer()){
        _Static_assert((unsigned)MOUNTS<=FILE_PAGE,"mount list fits on a single page");
        for(int i=0;i<MOUNTS;i++)if(file_devices[i].mounted){
            Item *it=browser.items+browser.count++;
            it->volume=i;
            copy_text(it->name,sizeof it->name,mounts[i]+1);
            it->dir=1;it->size=0;
        }
        append_text(number(browser.status,browser.count),browser.count==1?" drive":" drives");
        return;
    }
    if(ws_open(file_path(),64,&h)){file_message("Folder unavailable. Go up or refresh.");return;}
    int r=0;
    Item skipped;
    int first=browser.page*FILE_PAGE;
    int start=first&&FILE_CURSOR(h,browser.page,0)?first:0;
    for(int i=start;i<=first+FILE_PAGE;i++){
        // Save before the lookahead read so the next page keeps its first item.
        if(i!=start&&i%FILE_PAGE==0)(void)FILE_CURSOR(h,i/FILE_PAGE,1);
        Item *it=i>=first&&browser.count<FILE_PAGE?browser.items+browser.count:&skipped;
        r=next_item(h,it);
        if(r)break;
        if(i<first)continue;
        if(browser.count==FILE_PAGE){browser.more=1;break;}
        browser.count++;
    }
    if(ws_close(h)||r>1){browser.count=0;file_message("Read interrupted. Refresh the folder.");return;}
    char *p=number(browser.status,browser.count);
    p=append_text(p," items   /   Page ");number(p,browser.page+1);
    if(!browser.count)file_message("No entries on this page");
}
static int valid_name(const char *s){
    unsigned n=str_count(s);
    if(!n||n>255||s[0]==' '||s[n-1]==' '||s[n-1]=='.')return 0;
    for(;*s;s++)if(*s<32||*s>126||*s=='/'||*s=='\\'||*s==':')return 0;
    return 1;
}
static int file_join(char *out,const char *name){
    if(!valid_name(name)||str_count(file_path())+str_count(name)+2>PATH_CAP){
        file_message("Unsupported name or path too long");return 0;
    }
    char *p=append_text(out,file_path());
    if(p>out+1)*p++='/';
    append_text(p,name);
    return 1;
}
static void file_go_prefix(const char *path,unsigned n){
    while(n>1&&path[n-1]=='/')n--;
    if(!n||path[0]!='/'){file_message("Enter an absolute folder path");return;}
    if(browser.length&&(str_count(file_path())!=n||__builtin_memcmp(path,file_path(),n))){
        if(browser.index+1==FILE_HISTORY)browser.first=(browser.first+1)%FILE_HISTORY;
        else browser.index++;
    }
    browser.length=browser.index+1;
    char *dst=file_path();
    if(dst!=path)__builtin_memmove(dst,path,n);
    dst[n]=0;
    browser.page=0;file_list();
}
static unsigned file_path_len(const char *s){
    unsigned n=str_count(s);
    return n<PATH_CAP?n:PATH_CAP-1;
}
static void file_go(const char *path){file_go_prefix(path,file_path_len(path));}
static void file_history(int delta){
    int i=browser.index+delta;
    if(i<0||i>=browser.length)return;
    browser.index=i;browser.page=0;file_list();
}
static unsigned file_parent(const char *s){
    unsigned n=file_path_len(s);
    while(n&&s[n-1]!='/')n--;
    if(n)file_go_prefix(s,n);
    return n;
}
static void file_up(void){
    if(browser.mode==FILE_LIST)file_parent(file_path());
    else{browser.mode=FILE_LIST;browser.offset=0;file_message("Folder view");}
}
static int data_folder(void){
    int i=mount_id(file_path());
    return i>=0&&file_devices[i].rw;
}
#include "../notepad/document.h"
#ifdef NATIVE_X64_HOST
static void terminal_nx64(const char *path);
#endif
static void go_target(const char *);
static void file_open(void){
    if(!browser.count)return;
    char path[PATH_CAP];
    Item *f=browser.items+browser.sel;
    if(!file_join(path,f->name))return;
    if(f->dir){file_go(path);return;}
    if(mount_id(path)==1){file_message("EFI files are listed only. Contents are protected.");return;}
    if(!ws_idle()){file_message("Storage busy");return;}
#ifdef NATIVE_X64_HOST
    if(nx64_name(path)){
        if(!nx64_path(path)){file_message("Choose a .nx64 program under Home.");return;}
        // Opening a file, including a shortcut target, only asks to run it.
        browser.mode=FILE_RUN;browser.cancel=1;
        copy_text(browser.edit,PATH_CAP,path);
        edit_reset(&browser.editor,browser.edit,0);
        return;
    }
#endif
    if(note_open(path))return;
    if(under_path(path,HOME_PATH)&&is_shortcut(path)){
        char dst[PATH_CAP];
        if(!file_read_link(path,dst)){file_message("Invalid shortcut");return;}
        go_target(dst);return;
    }
    uint8_t *buf=(uint8_t *)document_buffer();
    int n=file_transfer(path,1,buf,FILE_LINES*72);
    if(n<0){file_message(n==FILE_NO_HANDLE?"Cannot open file":"Read failed");return;}
    int line=0,col=0;browser.preview[0][0]=0;
    for(int i=0;i<n;i++){
        if(!buf[i]){file_message("Binary file. Text preview unavailable.");return;}
        if(buf[i]=='\r')continue;
        if(buf[i]=='\n'||col==72){
            if(++line==FILE_LINES){line--;break;}
            col=0;browser.preview[line][0]=0;
            if(buf[i]=='\n')continue;
        }
        browser.preview[line][col++]=buf[i]>=32&&buf[i]<=126?buf[i]:' ';
        browser.preview[line][col]=0;
    }
    browser.lines=line+1;browser.mode=FILE_VIEW;browser.offset=0;
    file_message("Text preview   /   Up to 48 lines   /   Esc to close");
}
static void file_prompt(int mode){
    if(mode!=FILE_PATH&&!data_folder()){file_message("Changes are available in workspace and writable USB folders.");return;}
    if(mode>=FILE_RENAME&&!browser.count)return;
    browser.mode=mode;browser.cancel=0;
    copy_text(browser.edit,PATH_CAP,mode==FILE_PATH?file_path():mode==FILE_MKDIR?"":browser.items[browser.sel].name);
    edit_reset(&browser.editor,browser.edit,mode==FILE_RENAME||mode==FILE_PATH);
}
static void file_apply(void){
    char src[PATH_CAP],dst[PATH_CAP];
    int op=browser.mode;
    browser.mode=FILE_LIST;
    if(op==FILE_PATH){file_go(browser.edit);return;}
#ifdef NATIVE_X64_HOST
    if(op==FILE_RUN){
        if(desk.borrowed||!ws_idle()||browser.media!=(unsigned)ui_media()||
           browser.revision!=ws_revision(0)||browser.sel>=browser.count||
           !file_join(src,browser.items[browser.sel].name)||!same_text(src,browser.edit)){
            file_message("Drive busy or changed. Refresh before running.");return;
        }
        nav_open(APP_CONSOLE);
        terminal_nx64(src);
        return;
    }
#endif
    if(!data_folder()||!ws_idle()||browser.media!=(unsigned)ui_media()){
        file_message("Drive busy or changed. Refresh before retrying.");return;
    }
    if(op>=FILE_RENAME&&browser.revision!=ws_revision(mount_id(file_path()))){
        file_message("Drive contents changed. Refresh before retrying.");return;
    }
    if(!file_join(dst,browser.edit))return;
    int r;
    if(op==FILE_MKDIR)r=ws_change(14,dst,NULL);
    else{
        if(browser.sel>=browser.count)return;
        Item *it=browser.items+browser.sel;
        unsigned a[3];
        if(!file_join(src,it->name))return;
        if(standard_place(src)){file_message("This is a standard Home folder.");return;}
        if(ws_stat(src,0,a)||it->size!=(((uint64_t)a[2]<<32)|a[0])||
           it->dir!=((a[1]&0170000)==0040000)){file_message("Item changed. Refresh before retrying.");return;}
        if(op==FILE_REMOVE&&under_path(src,HOME_PATH)&&!under_path(src,TRASH_PATH)){
            if(str_count(it->name)+sizeof TRASH_PATH+1>PATH_CAP)return;
            append_text(append_text(dst,TRASH_PATH "/"),it->name);
            if(ws_stat(dst,0,a)!=2){file_message("Name in use in Trash. Rename the item first.");return;}
            r=ws_change(18,src,dst);
        }else r=op==FILE_RENAME?ws_change(18,src,dst):ws_change(it->dir?15:13,src,NULL);
    }
    if(!r)file_list();
    file_message(r?"Change failed. Check write access, name or folder contents.":"Change saved");
}
static void file_page(int step){
    if(browser.mode!=FILE_LIST)return;
    if((step>0&&browser.more&&browser.page<65535)||(step<0&&browser.page)){
        browser.page+=step;file_list();
    }
}
static void file_step(int n){
    if(browser.mode==FILE_VIEW){file_scroll(desk.windows[APP_FILES].b);return;}
    if(!browser.count)return;
    // A zero step only re-clamps selection after resize. It must never page.
    if(n>0&&browser.sel+n>=browser.count&&browser.more){file_page(1);return;}
    if(n<0&&browser.sel+n<0&&browser.page){file_page(-1);browser.sel=browser.count?browser.count-1:0;}
    else browser.sel=clamp_value(browser.sel+n,0,browser.count-1);
    browser.offset=reveal_row(browser.offset,browser.sel,file_rows());
}
static void file_key(int k,int mods){
    if((mods&KEY_REPEAT)&&(k==HID_ENTER||
           (browser.mode==FILE_LIST&&k==HID_DELETE)))return;
    if(browser.mode>=FILE_PATH){
        if(k==HID_TAB)browser.cancel^=1;
        else if(k==HID_ESC||(k==HID_ENTER&&browser.cancel))browser.mode=FILE_LIST;
        else if(k==HID_ENTER)file_apply();
        else if(browser.mode<FILE_REMOVE&&!browser.cancel)
            line_edit(&browser.editor,browser.edit,PATH_CAP,k,mods);
        return;
    }
    if(k==HID_ESC&&browser.mode==FILE_LIST){win_action(APP_FILES,WIN_CLOSE);return;}
    if(k==HID_ESC||k==HID_BACKSPACE||((mods&MOD_ALT)&&k==HID_UP)){file_command(ACT_UP);return;}
    if(browser.mode==FILE_VIEW){scroll_key(file_scroll(desk.windows[APP_FILES].b),k);return;}
    if(k==HID_UP||k==HID_DOWN)file_step(k==HID_DOWN?1:-1);
    else if(k==HID_HOME||k==HID_END)file_step(row_key(k,browser.sel,0,browser.count-1)-browser.sel);
    else if(k==HID_ENTER)file_command(ACT_OPEN);
    else if(k==HID_PAGE_UP||k==HID_PAGE_DOWN){
        int step=k==HID_PAGE_UP?-1:1;
        if(computer())file_step(step*file_rows());else file_page(step);
    }
    else if(k==HID_RIGHT||k==HID_LEFT)file_command(k==HID_RIGHT?ACT_FORWARD:ACT_BACK);
    else if(k==HID_DELETE)file_command(ACT_DELETE);
    else if(mods&MOD_CTRL){
        if(k==HID_L)file_command(ACT_PATH);
        if(k==HID_N)file_command(ACT_CREATE);
        if(k==HID_R)file_command(ACT_REFRESH);
        if(k==HID_E)file_command(ACT_RENAME);
    }
}
