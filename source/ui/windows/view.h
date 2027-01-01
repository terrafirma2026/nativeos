// One registration per window. Optional handlers are NULL and the shell
// owns common menu, sidebar, scrolling and title-bar behavior.
typedef struct {
    const char *name;
    unsigned color;
    Bounds initial;
    const MenuBar *menus;
    Popup (*popup)(int,Popup);
    const NavPane *nav;
    int (*body)(Bounds); // 0 pauses at body_row, 1 completes the body.
    const char *(*title)(char *);
    int (*modal)(void);
    void (*key)(int,int);
    void (*click)(Bounds,int,int);
    void (*context)(Bounds,int,int);
    Scroll (*scroll)(Bounds);
    int (*wheel)(Bounds,int,int);
    int (*close)(void);
} WindowView;
static const WindowView apps[APPS];
static const MenuBar *app_menus(int id){
    return (unsigned)id<APPS?apps[id].menus:NULL;
}
static int app_modal(int id){return (unsigned)id<APPS&&apps[id].modal&&apps[id].modal();}
static const char *app_title(int id,char *title){
    return apps[id].title?apps[id].title(title):apps[id].name;
}
static void app_key(int id,int key,int mods){
    LIFE_SCOPE(tasks+id);
    if(apps[id].key)apps[id].key(key,mods);
    else if(key==HID_ESC)win_action(id,WIN_CLOSE);
}
static Scroll app_scroll(int id){
    if((unsigned)id>=APPS||!apps[id].scroll)return (Scroll){0};
    return apps[id].scroll(desk.windows[id].b);
}
static void app_wheel(int id,int wheel,int x){
    LIFE_SCOPE(tasks+id);
    if(app_modal(id))return;
    if(apps[id].wheel&&apps[id].wheel(desk.windows[id].b,wheel,x))return;
    Scroll s=app_scroll(id);
    scroll_to(s,s.top-3*clamp_value(wheel,-32,32));
}
static void app_click(int id,Bounds b,int x,int y,int right){
    LIFE_SCOPE(tasks+id);
    const WindowView *v=apps+id;
    if(app_modal(id)){
        if(!right&&v->click)v->click(b,x,y);
        return;
    }
    if(right){
        if(v->context&&y>=b.y+(v->nav?CONTENT_Y:APP_TOP)&&(!v->nav||x>=b.x+SIDE))
            v->context(b,x,y);
        else popup(MENU_WINDOW,x,y,id);
        return;
    }
    int tab=menu_tab_at(id,x,y);
    if(tab>=0){menu_tab_open(id,tab);return;}
    if(v->nav&&nav_click(v->nav,b,x,y))return;
    if(scroll_press(app_scroll(id),id,x,y))return;
    if(v->click)v->click(b,x,y);
}
