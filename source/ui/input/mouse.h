static void drag_event(int x,int y){
    Bounds *b=&desk.windows[desk.owner].b;
    if(desk.drag==DRAG_MOVE){
        b->x=clamp_value(x-desk.grab_x,0,desktop_width-b->w);
        b->y=clamp_value(y-desk.grab_y,0,task_y-b->h-1);
    }else if(desk.drag==DRAG_SIZE){
        b->w=clamp_value(x-b->x+desk.grab_x,window_min_w(desk.owner),desktop_width-b->x);
        b->h=clamp_value(y-b->y+desk.grab_y,window_min_h(desk.owner),task_y-b->y-1);
        if(desk.owner==APP_FILES&&browser.mode<=FILE_VIEW)file_step(0);
    }else if(desk.drag==DRAG_SCROLL){
        scroll_drag(app_scroll(desk.owner),y);
    }
}

enum { TASK_START_END=113, TASK_APPS_END=116+44*APPS };
static int task_app(int x){return clamp_value((x-116)/44,0,APPS-1);}
// Both borrowed input and normal dispatch must resolve the same target.
static int popup_at(int x,int y){
    if(!hit(x,y,desk.menu_x,desk.menu_y+6,POPUP_WIDTH,menu_items()*POPUP_STEP))return -1;
    return (y-desk.menu_y-6)/POPUP_STEP;
}
static int window_at(int x,int y){
    for(int i=APPS-1;i>=0;i--){
        int id=desk.order[i];
        if(shown(id)&&contains(desk.windows[id].b,x,y))return id;
    }
    return -1;
}
static void mouse_event(UiInput e){
    int x=e.x,y=e.y,edge=e.buttons&~desk.buttons;
    desk.buttons=e.buttons;
    if(power_dialog.request){if(edge&1)power_click(x,y);return;}
    if(desk.drag==DRAG_LEVEL){level_drag(x,!(e.buttons&1));return;}
    if(desk.drag==DRAG_MONITOR){display_drag(x,y,!(e.buttons&1));return;}
    if(!(e.buttons&1))desk.drag=0;
    if(desk.drag){drag_event(x,y);return;}
    if(desk.menu){
        if(desk.menu==MENU_BAR){
            int tab=menu_tab_at(desk.owner,x,y);
            if(tab>=0){
                if(tab!=desk.tab)menu_tab_open(desk.owner,tab);
                else if(edge)desk.menu=0;
                return;
            }
        }
        int row=popup_at(x,y);
        if(row>=0)desk.item=row;
        if(edge){if(row>=0&&(edge&1))menu_choose();else desk.menu=0;}
        return;
    }
    if(e.wheel){
        // Scroll the topmost window under the pointer without stealing focus.
        int id=window_at(x,y);
        if(id>=0)app_wheel(id,e.wheel,x);
        return;
    }
    if((edge&24)&&foreground()==APP_FILES&&!files_modal()){
        file_command(edge&8?ACT_BACK:ACT_FORWARD);return;
    }
    if(!(edge&3))return;
    int right=edge&2;
    Bounds primary=desktop_area();
    if(on_bar(x,y,primary)){
        x-=primary.x;
        if(x>=primary.w-460)x-=primary.w-1600;
        else if(x>=TASK_APPS_END){if(right)popup(MENU_DESK,x+primary.x,y,0);return;}
        if(x<TASK_START_END)popup(MENU_START,7,task_y,0);
        else if(x<TASK_APPS_END){
            int id=task_app(x);
            if(id>=DESKTOP_ICONS&&!desk.windows[id].visible)return;
            if(right&&shown(id))popup(MENU_WINDOW,x+primary.x,y,id);
            else if(id==foreground())win_action(id,WIN_MINIMIZE);
            else nav_open(id);
        }else if(x>=1140&&x<1446)nav_open(GO_SETTINGS+SEC_NETWORK);
        else if(x>=1446&&x<1526)nav_open(GO_SETTINGS+SEC_CPU);
        else if(x>=1582)conceal();
        else if(right)popup(MENU_DESK,x+primary.x+primary.w-1600,y,0);
        return;
    }
    int id=window_at(x,y);
    if(id>=0){
        Window *w=desk.windows+id;Bounds b=w->b;
        focus_app(id);desk.owner=id;
        int xx=x-b.x,yy=y-b.y;
        if(yy<TITLE_H){
            if(right){popup(MENU_WINDOW,x,y,id);return;}
            if(xx>=b.w-132){win_action(id,(xx-b.w+132)/44);return;}
            unsigned long long now=ui_ms();
            if(desk.last_win==id&&now-desk.last_click<360){desk.last_win=-1;win_action(id,WIN_MAXIMIZE);return;}
            desk.last_win=id;desk.last_click=now;desk.last_row=-1;
            if(!w->full){desk.drag=DRAG_MOVE;desk.grab_x=xx;desk.grab_y=yy;}
        }else if(!w->full&&xx>=b.w-21&&yy>=b.h-21){
            desk.drag=DRAG_SIZE;desk.grab_x=b.w-xx;desk.grab_y=b.h-yy;
        }else app_click(id,b,x,y,right);
        return;
    }
    if(right)popup(MENU_DESK,x,y,0);
    else desktop_open(icon_at(primary,x,y));
}
