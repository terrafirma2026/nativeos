// Directory listing, icons and shortcuts all use the same mounted paths.
enum { PLACE_HOME, PLACE_FIRST, PLACE_PC=PLACE_FIRST+PERSONAL, PLACE_NET, PLACE_USB };
static int usb_at(int row){
    for(int i=2;i<MOUNTS;i++)if(file_devices[i].mounted&&row--==0)return i;
    return -1;
}
static void drive_name(char *s,int i){
    if(i<2)append_text(s,i?"EFI System":"Filesystem");
    else number(append_text(s,"USB Drive "),i-1);
}
// Painting and opening a sidebar row must resolve the same mount.
static const char *sidebar_target(int row,char *title){
    if(row<0||row==PLACE_NET)return NULL;
    if(row>=PLACE_USB){
        int i=usb_at(row-PLACE_USB);
        if(i<0)return NULL;
        if(title)drive_name(title,i);
        return mounts[i];
    }
    const char *path=row==PLACE_HOME?HOME_PATH:row==PLACE_PC?"/":personal[row-PLACE_FIRST];
    if(title)append_text(title,row==PLACE_HOME?"Home":row==PLACE_PC?"Computer":path+sizeof HOME_PATH);
    return path;
}
static void sidebar_open(int row){
    const char *target=sidebar_target(row,NULL);
    if(target)file_go(target);
    else if(row==PLACE_NET)nav_open(GO_SETTINGS+SEC_NETWORK);
}
static void files_location(char *s){display_path(s,file_path());}
static int files_row(int row,char *title,int *selected){
    if(row==PLACE_NET){append_text(title,"Network");return 1;}
    const char *target=sidebar_target(row,title);
    *selected=target&&same_text(target,file_path());
    return target!=NULL;
}
static void files_button(int action){
    static const int commands[]={
        [NAV_BACK]=ACT_BACK,[NAV_NEXT]=ACT_FORWARD,[NAV_UP]=ACT_UP,
        [NAV_PATH]=ACT_PATH,[NAV_ACTION]=ACT_REFRESH
    };
    if((unsigned)action<sizeof commands/sizeof commands[0])file_command(commands[action]);
}
static int files_enabled(int action){
    if(action==NAV_BACK)return browser.index>0;
    if(action==NAV_NEXT)return browser.index+1<browser.length;
    if(action==NAV_UP)return !computer()||browser.mode==FILE_VIEW;
    return 1;
}
static const NavPane files_nav={"Refresh",NAV_REFRESH,PLACE_USB+MOUNTS-2,files_location,files_row,sidebar_open,files_button,files_enabled};
static void drive_icon(int x,int y,int usb){
    if(usb){
        box(x+10,y,19,14,0xc2cee2);
        box(x+14,y+3,4,5,0x576484);box(x+22,y+3,4,5,0x576484);
        rect(x+5,y+11,29,27,3,0x5587b7);
        box(x+5,y+13,29,5,0x8fc4f6);box(x+15,y+31,9,2,0x153153);
    }else{
        rect(x,y+6,41,28,3,0x8396ae);
        rect(x+2,y+5,37,19,2,0xc5d3e7);
        box(x+3,y+23,35,8,0x26324a);
        box(x+7,y+26,12,2,0x879ab5);
        box(x+31,y+26,4,2,GREEN);
    }
}
static int drive_rows(Bounds b,int x,int y,int edge){
    if(!body_row){
        label(x,y+27,edge,20,FG,"Devices and drives");
        box(x,y+34,edge-x,1,DESK_EDGE);
    }
    for(int row=body_row;row<file_rows()&&row+browser.offset<browser.count;row++){
        int idx=row+browser.offset,top=b.y+LIST_Y+row*DRIVE_STEP;
        char name[48],s[90];
        int i=browser.items[idx].volume;
        if(idx==browser.sel)box(x-3,top,edge-x-6,85,DESK_SEL);
        drive_icon(x+12,top+21,i>=2);
        int a=x+70,r=edge-20;
        drive_name(name,i);
        label(a,top+24,a+124,19,FG,name);
        label(a+129,top+24,r-96,15,DESK_DIM,mounts[i]);
        int rw=file_devices[i].rw;
        label(r-92,top+24,r,15,rw?GREEN:WARM,rw?"Read / write":"Read only");
        uint64_t total=file_devices[i].total,avail=file_devices[i].available;
        box(a,top+36,r-a,8,0x465274);
        if(total&&avail<=total){
            int used=(int)((total-avail)*(r-a)/total);
            if(used)box(a,top+36,used,8,0x6cb7f1);
            char *p=capacity(s,avail,total<(1ULL<<30));
            capacity(append_text(p," free of "),total,total<(1ULL<<30));
        }else append_text(s,"Capacity unavailable");
        label(a,top+67,r-80,16,DESK_DIM,s);
        const char *media=i>=2?"USB":"NVMe";
#ifdef NATIVE_PORTABLE
        if(!i&&portable_live())media="RAM";
#ifdef NATIVE_ARM64
        else if(!i)media=board_media();
#elif defined(NATIVE_AHCI_STORAGE_H)
        else if(!i&&ahci.selected)media="SATA";
#endif
#endif
        label(r-92,top+67,r,15,DESK_DIM,media);
        if(body_pause(row+1))return 0;
    }
    return 1;
}
static void file_send_home_or_desktop(void){
    char src[PATH_CAP],dst[PATH_CAP];
    if((unsigned)browser.sel>=(unsigned)browser.count||!under_path(file_path(),HOME_PATH)||!ws_idle())return;
    if(browser.revision!=ws_revision(0)){file_message("Drive contents changed. Refresh first.");return;}
    Item *f=browser.items+browser.sel;
    if(!file_join(src,f->name))return;
    if(same_text(file_path(),TRASH_PATH)){
        unsigned a[3];
        append_text(append_text(dst,HOME_PATH "/"),f->name);
        if(ws_stat(dst,0,a)!=2||ws_change(18,src,dst)){
            file_message("Cannot move to Home. Check for a matching name.");return;
        }
        file_list();file_message("Moved to Home");return;
    }
    if(!f->dir&&is_shortcut(f->name)){file_message("This item is already a shortcut.");return;}
    if(str_count(f->name)>250){file_message("Shortcut name too long.");return;}
    append_text(append_text(append_text(dst,DESKTOP_PATH "/"),f->name),".link");
    int r=file_transfer(dst,2|8|32,src,str_count(src));
    if(r<0){file_message(r==FILE_NO_HANDLE?"Cannot create shortcut. Check Desktop for a duplicate.":"Shortcut write failed.");return;}
    file_list();file_message("Shortcut created on the desktop");
}
static void go_target(const char *path){
    unsigned a[3];
    if(!ws_idle()||ws_stat(path,0,a)){file_message("Target unavailable.");return;}
    if((a[1]&0170000)==0040000){file_go(path);return;}
    unsigned n=file_parent(path);
    if(!n)return;
    // Open by exact name, including items past the first page.
    for(int page=0;page<16;page++){
        for(int i=0;i<browser.count;i++)if(same_text(browser.items[i].name,path+n)){
            browser.sel=i;file_step(0);
            if(!is_shortcut(path))file_open();
            return;
        }
        if(!browser.more)break;
        file_page(1);
    }
    file_message("Open the item from its folder.");
}
static void desktop_open(int id){
    if(id<0||id>=desktop_entries())return;
    if(id==APP_FILES){nav_open(GO_COMPUTER);return;}
    if(id<DESKTOP_ICONS){nav_open(id);return;}
    Item *f=folder.items+id-DESKTOP_ICONS;
    char path[PATH_CAP];append_text(append_text(path,DESKTOP_PATH "/"),f->name);
    nav_open(GO_DESKTOP_DIR);
    if(!f->dir&&is_shortcut(f->name)){
        char dst[PATH_CAP];
        if(!file_read_link(path,dst)){file_message("Invalid shortcut");return;}
        go_target(dst);
    }else go_target(path);
}
// Context menu, keyboard, toolbar and menu bar all execute these commands.
static void file_command(int cmd){
    switch(cmd){
    case ACT_OPEN:if(browser.mode==FILE_LIST)file_open();else file_up();break;
    case ACT_CREATE:file_prompt(FILE_MKDIR);break;
    case ACT_RENAME:file_prompt(FILE_RENAME);break;
    case ACT_DELETE:file_prompt(FILE_REMOVE);break;
    case ACT_PATH:file_prompt(FILE_PATH);break;
    case ACT_SHORTCUT:file_send_home_or_desktop();break;
    case ACT_REFRESH:file_list();break;
    case ACT_UP:file_up();break;
    case ACT_BACK:case ACT_FORWARD:file_history(cmd==ACT_FORWARD?1:-1);break;
    }
}
