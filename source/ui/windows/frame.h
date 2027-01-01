static void window_frame(int id,Bounds b,int focus){
    int x=b.x,y=b.y,w=b.w,h=b.h;
    begin_layer();
    box(x-2,y-2,w+4,h+4,focus?0x647294:DESK_EDGE);
    box(x,y,w,h,DESK_BG);
    box(x,y,w,TITLE_H,focus?0x272942:DESK_BAR);
    box(x+12,y+8,11,11,apps[id].color);
    char title[80];
    label(x+32,y+20,x+w-160,18,FG,app_title(id,title));
    box(x+w-117,y+18,13,2,FG);
    box(x+w-73,y+8,14,12,FG);box(x+w-71,y+10,10,8,focus?0x272942:DESK_BAR);
    if(desk.windows[id].full){box(x+w-69,y+5,14,2,FG);box(x+w-56,y+5,2,11,FG);}
    stroke(x+w-27,y+9,x+w-17,y+19,2,0xffb7b4);
    stroke(x+w-27,y+19,x+w-17,y+9,2,0xffb7b4);
    box(x,y+h-30,w,30,DESK_BAR);
    if(!desk.windows[id].full){
        stroke(x+w-16,y+h-4,x+w-4,y+h-16,1,DESK_DIM);
        stroke(x+w-9,y+h-4,x+w-4,y+h-9,1,DESK_DIM);
    }
    window_menu_bar(id,b);
    if(apps[id].nav)nav_draw(apps[id].nav,b,focus&&!app_modal(id));
}
