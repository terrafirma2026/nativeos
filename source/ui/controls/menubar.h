// Optional window menu. All windows use the same titlebar, popup list,
// pointer bounds and keyboard dispatch. Applications supply commands only.
#define MENU_GROUP(name,key,width,list) {name,key,width,sizeof(list)/sizeof(list[0]),list}
#define MENU_MODEL(groups,fn) {groups,sizeof(groups)/sizeof(groups[0]),fn}
typedef struct {const MenuEntry *rows;int count;void (*choose)(int);} Popup;
typedef struct {char name[5];uint8_t key,width,count;const MenuEntry *items;} MenuGroup;
typedef struct {
    const MenuGroup *groups;
    int count;
    void (*choose)(int);
} MenuBar;
static const MenuBar *app_menus(int id);
static int app_modal(int id);
static Bounds menu_tab(const MenuBar *bar,Bounds b,int at){
    int left=b.x+4;
    for(int i=0;i<at;i++)left+=bar->groups[i].width;
    return (Bounds){left,b.y+TITLE_H,bar->groups[at].width,MENU_BAR_H-1};
}
static int menu_tab_at(int id,int x,int y){
    const MenuBar *bar=app_menus(id);
    if(bar&&!app_modal(id))for(int i=0;i<bar->count;i++)
        if(contains(menu_tab(bar,desk.windows[id].b,i),x,y))return i;
    return -1;
}
static void menu_tab_open(int id,int tab){
    const MenuBar *bar=app_menus(id);
    if(!bar||app_modal(id))return;
    desk.tab=(tab+bar->count)%bar->count;
    Bounds r=menu_tab(bar,desk.windows[id].b,desk.tab);
    popup(MENU_BAR,r.x,r.y+r.h+1,id);
}
static int menu_tab_key(int id,int key,int mods){
    const MenuBar *bar=app_menus(id);
    if(!bar||app_modal(id))return 0;
    if(mods&MOD_ALT)for(int i=0;i<bar->count;i++){
        if(bar->groups[i].key==key){menu_tab_open(id,i);return 1;}
    }
    if(desk.menu==MENU_BAR&&(key==HID_LEFT||key==HID_RIGHT)){
        menu_tab_open(id,desk.tab+(key==HID_RIGHT?1:-1));return 1;
    }
    return 0;
}
static void window_menu_bar(int id,Bounds b){
    const MenuBar *bar=app_menus(id);
    if(!bar)return;
    int top=b.y+TITLE_H;
    box(b.x,top,b.w,MENU_BAR_H-1,DESK_BAR);
    box(b.x,top+MENU_BAR_H-1,b.w,1,DESK_EDGE);
    for(int i=0;i<bar->count;i++){
        Bounds r=menu_tab(bar,b,i);
        int active=desk.menu==MENU_BAR&&desk.owner==id&&desk.tab==i;
        if(active)box(r.x,r.y,r.w,r.h,DESK_SEL);
        label(r.x+10,r.y+20,r.x+r.w-3,16,active?DESK_ACCENT:FG,bar->groups[i].name);
    }
}
