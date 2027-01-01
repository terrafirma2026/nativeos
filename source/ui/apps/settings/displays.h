// Settings and Device Manager consume the same immutable driver snapshot.
// Only the temporary rectangle moves during a drag. The connector list is
// checked again before committing a layout to the display driver.
static struct {
    UiMonitor list[DISPLAY_MAX];
    unsigned revision,count,selected,loaded,scale;
    int x,y;
    const char *message;
} displays={.scale=100};
static struct {
    UiMode entries[UI_MODE_MAX];
    unsigned count,current,choice,remaining;
} timing;
static void display_select(unsigned index){
    displays.selected=index;
    displays.message=NULL;
    timing.count=timing.current=timing.choice=0;
    if(index>=displays.count)return;
    const UiMonitor *m=displays.list+index;
    if(!display_independent(m))return;
    unsigned n=ui_modes(m->id,timing.entries,&timing.current);
    if(n>UI_MODE_MAX||timing.current>=n)return;
    timing.count=n;timing.choice=timing.current;
}
static int display_sync(void){
    unsigned seconds=ui_mode_trial(),before=timing.remaining;
    if(seconds!=before){timing.remaining=seconds;desk.dirty=1;}
    unsigned rev=ui_display_revision();
    if(displays.loaded&&rev==displays.revision&&!!seconds==!!before)return 0;
    int had=displays.count!=0;
    unsigned id=had?displays.list[displays.selected].id:0;
    displays.count=ui_monitors(displays.list);
    displays.loaded=1;displays.revision=rev;
    unsigned selected=0;
    for(unsigned i=0;i<displays.count;i++){
        if(had&&displays.list[i].id==id){selected=i;break;}
        if(displays.list[i].primary)selected=i;
    }
    display_select(selected);
    if(before&&!seconds)displays.message="Display trial ended.";
    if(desk.drag==DRAG_MONITOR)desk.drag=DRAG_NONE;
    desk.dirty=1;
    return 1;
}
#include "modes.h"
static const char *display_role(const UiMonitor *m){
    if(!m->active)return "Connected, inactive";
    if(m->mirrored)return "Mirrored";
    return m->primary?"Main display":"Extended";
}
static void display_mode(char *s,const UiMonitor *m){
    if(!m->width||!m->height){append_text(s,"Mode unknown");return;}
    unsigned w=m->width,h=m->height;
    while(h){unsigned rem=w%h;w=h;h=rem;}
    char *p=number(append_text(number(s,m->width)," x "),m->height);
    p=number(append_text(number(append_text(p,"   "),m->width/w),":"),m->height/w);
    if(timing.count&&m==displays.list+displays.selected){
        UiMode c=timing.entries[timing.current];
        if(c.width==m->width&&c.height==m->height&&c.millihz){
            mode_rate(append_text(p,"   "),c.millihz);
            return;
        }
    }
    if(m->hz)append_text(number(append_text(p,"   EDID "),m->hz)," Hz");
}
// A single scale spans the entire desktop. Fit small primary displays
// without letting the combined width of several outputs affect density.
static int display_limit(void){
    Damage p=desktop_primary();
    int x=p.w*100/1024,y=p.h*100/600;
    return x<y?x:y;
}
static int display_scale_ok(int percent){
    int limit=display_limit();
    if(percent==100&&limit<100)return limit>75&&displays.scale==75;
    return percent>=75&&percent<=200&&percent<=limit;
}
static void display_fit(unsigned id,Bounds *b,Bounds area){
    if(!b->w||!b->h)return;
    b->w=clamp_value(b->w,window_min_w(id),area.w);
    b->h=clamp_value(b->h,window_min_h(id),area.h);
    b->x=clamp_value(b->x,area.x,area.x+area.w-b->w);
    b->y=clamp_value(b->y,area.y,area.y+area.h-b->h);
}
static void display_reflow(void){
    static Bounds previous;
    int limit=display_limit(),scale=displays.scale;
    if(scale>limit)scale=limit<100?limit:100;
    Damage old=desktop_view;
    desktop_view=(Damage){0,0,16*scale,9*scale};
    desktop_width=grid_x(screen.width-1)+1;
    desktop_height=grid_y(screen.height-1)+1;
    task_y=desktop_height-BAR_H;
    Bounds area=desktop_area();
    for(unsigned i=0;i<APPS;i++){
        Window *w=desk.windows+i;
        Bounds *b=w->full?&w->restore:&w->b;
        b->x+=area.x-previous.x;b->y+=area.y-previous.y;
        display_fit(i,b,area);
        if(w->full)w->b=area;
    }
    previous=area;
    // Mouse events already in the FIFO were mapped using the old density.
    for(unsigned i=desk.head;i!=desk.tail;i=(i+1)%INPUT_QUEUE){
        UiInput *e=&desk.queue[i];
        if(!e->key){
            e->x=(int)((int64_t)e->x*old.w/desktop_view.w);
            e->y=(int)((int64_t)e->y*old.h/desktop_view.h);
        }
    }
    desk.menu=desk.drag=0;desk.last_win=-1;
    panel_valid=0;desk.dirty=1;
}
static int display_step(int delta){
    int scale=desktop_view.w/16;
    return delta>0?(scale/25+1)*25:((scale-1)/25)*25;
}
static void display_scale(int delta){
    int next=display_step(delta);
    if(!display_scale_ok(next))return;
    displays.scale=next;display_reflow();
#if defined(NATIVE_OUTPUT) || defined(BOARD_DISPLAY_ADAPTER)
    save_display();
#endif
}
typedef struct {
    Bounds area,tile[DISPLAY_MAX];
    int span,pixels;
    unsigned active;
} DisplayMap;
static int map_px(const DisplayMap *map,int n){
    return (int)(((int64_t)n*map->pixels+map->span/2)/map->span);
}
static DisplayMap display_map(Bounds body){
    DisplayMap map={.area={body.x,body.y,body.w,display_map_height(body)}};
    int l=0,r=0,t=0,b=0;
    for(unsigned i=0;i<displays.count;i++){
        const UiMonitor *m=displays.list+i;
        if(!display_independent(m))continue;
        int right=m->x+(int)m->width,bottom=m->y+(int)m->height;
        if(!map.active||m->x<l)l=m->x;
        if(!map.active||m->y<t)t=m->y;
        if(!map.active||right>r)r=right;
        if(!map.active||bottom>b)b=bottom;
        map.active++;
    }
    int parked=displays.count-map.active;
    int w=body.w-36-((parked+2)/3)*46,h=map.area.h-36;
    if((int64_t)(r-l)*h>(int64_t)(b-t)*w){map.span=r-l;map.pixels=w;}
    else{map.span=map.active?b-t:1;map.pixels=h;}
    int x=body.x+18+(w-map_px(&map,r-l))/2;
    int y=body.y+18+(h-map_px(&map,b-t))/2;
    int k=0;
    for(unsigned i=0;i<displays.count;i++){
        const UiMonitor *m=displays.list+i;
        if(!display_independent(m)){
            map.tile[i]=(Bounds){body.x+body.w-56-(k/3)*46,body.y+4+(k%3)*29,40,26};k++;
            continue;
        }
        map.tile[i]=(Bounds){x+map_px(&map,m->x-l),y+map_px(&map,m->y-t),
            clamp_value(map_px(&map,m->width),3,w),clamp_value(map_px(&map,m->height),3,h)};
    }
    return map;
}
// Rebase every layout on its primary. Copy only at commit, after checking
// the output list again. Failed moves leave the snapshot untouched.
static void display_submit(unsigned primary,int x,int y){
    if(display_sync()||timing.remaining||primary>=displays.count)return;
    UiMonitor layout[DISPLAY_MAX];
    __builtin_memcpy(layout,displays.list,displays.count*sizeof *layout);
    layout[displays.selected].x=x;layout[displays.selected].y=y;
    int left=layout[primary].x,top=layout[primary].y;
    for(unsigned i=0;i<displays.count;i++){
        layout[i].primary=i==primary;
        if(display_independent(layout+i)){layout[i].x-=left;layout[i].y-=top;}
    }
    if(!ui_arrange(layout,displays.count)){
        displays.message="This arrangement is unavailable. The previous layout is still active.";
        return;
    }
    display_sync();
#if defined(NATIVE_OUTPUT) || defined(BOARD_DISPLAY_ADAPTER)
    save_display();
#endif
}
static void display_primary(void){
    if(display_sync()||!displays.count)return;
    const UiMonitor *m=displays.list+displays.selected;
    if(!m->primary&&m->selectable)display_submit(displays.selected,m->x,m->y);
}
// Move to the closest free edge. Never leave a pointer-sized gap between
// adjacent displays. Alignment near the top, bottom or centre snaps exactly.
static int display_align(int requested,int start,int extent,int size,int tolerance){
    int stop=start+extent-size;
    int align[3]={start,stop,(start+stop)/2};
    if(!tolerance&&(requested+size<=start||requested>=start+extent))return start;
    for(int i=0;i<3;i++)if(requested>=align[i]-tolerance&&requested<=align[i]+tolerance)return align[i];
    int overlap=clamp_value(size<extent?size:extent,1,64);
    return clamp_value(requested,start-size+overlap,start+extent-overlap);
}
static void display_place(int x,int y,int tolerance){
    unsigned pick=displays.selected,primary=DISPLAY_MAX;
    const UiMonitor *m=displays.list+pick;
    if(!display_independent(m))return;
    int w=m->width,h=m->height,best_x=m->x,best_y=m->y;
    int64_t best=INT64_MAX;
    for(unsigned i=0;i<displays.count;i++){
        const UiMonitor *a=displays.list+i;
        if(a->primary)primary=i;
        if(i==pick||!display_independent(a))continue;
        int end=a->x+(int)a->width,bottom=a->y+(int)a->height;
        int xx=display_align(x,a->x,a->width,w,tolerance);
        int yy=display_align(y,a->y,a->height,h,tolerance);
        int left[4]={a->x-w,end,xx,xx},top[4]={yy,yy,a->y-h,bottom};
        for(int side=0;side<4;side++){
            int l=left[side],t=top[side];
            int64_t dx=l-x,dy=t-y,cost=dx*dx+dy*dy;
            if(cost>=best)continue;
            unsigned j=0;
            for(;j<displays.count;j++){
                const UiMonitor *q=displays.list+j;
                if(j!=pick&&display_independent(q)&&l<q->x+(int)q->width&&l+w>q->x&&
                   t<q->y+(int)q->height&&t+h>q->y)break;
            }
            if(j==displays.count){best=cost;best_x=l;best_y=t;}
        }
    }
    if(best_x!=m->x||best_y!=m->y)display_submit(primary,best_x,best_y);
}
static Bounds settings_body(Bounds b);
static void display_drag(int x,int y,int release){
    if(desk.section!=SEC_DISPLAY||display_sync()||!displays.count){desk.drag=DRAG_NONE;return;}
    displays.x=x-desk.grab_x;displays.y=y-desk.grab_y;
    if(!release)return;
    desk.drag=DRAG_NONE;
    if(displays.x>-4&&displays.x<4&&displays.y>-4&&displays.y<4)return;
    DisplayMap map=display_map(settings_body(desk.windows[APP_SETTINGS].b));
    const UiMonitor *m=displays.list+displays.selected;
    display_place(m->x+(int)((int64_t)displays.x*map.span/map.pixels),
                  m->y+(int)((int64_t)displays.y*map.span/map.pixels),8*map.span/map.pixels);
}
static void display_key(int key,int mods){
    unsigned n=displays.count;
    if((mods&MOD_SHIFT)&&key>=HID_RIGHT&&key<=HID_UP&&n>1){
        UiMonitor *m=displays.list+displays.selected;
        if(!(mods&KEY_REPEAT))display_place(key==HID_LEFT?-65536:key==HID_RIGHT?65536:m->x,
            key==HID_UP?-65536:key==HID_DOWN?65536:m->y,0);
        return;
    }
    if((key==HID_RIGHT||key==HID_LEFT)&&n){
        display_select((displays.selected+(key==HID_LEFT?n-1:1))%n);
    }
    if(mods&KEY_REPEAT)return;
    if(key==HID_V||key==HID_H)mode_step(key==HID_H,(mods&MOD_SHIFT)?-1:1);
    if(key==HID_ENTER&&mode_pending())mode_apply();
    else if(key==HID_M||key==HID_ENTER)display_primary();
    if(key==HID_R)ui_detect();
    if(key==HID_MINUS||key==HID_KP_MINUS)display_scale(-25);
    if(key==HID_EQUAL||key==HID_KP_PLUS)display_scale(25);
}
enum {DISP_DETECT,DISP_MAKE,DISP_SMALLER,DISP_BIGGER,DISP_BUTTONS};
static const Button display_buttons[DISP_BUTTONS]={{-94,-65,94},{0,44,145},{224,44,30},{312,44,30}};
static Bounds display_controls(Bounds body,int wallpaper){
    body.y+=display_map_height(body)+(wallpaper?124:0);
    return body;
}
static int display_click(Bounds body,int x,int y){
    if(display_sync())return 1;
    DisplayMap map=display_map(body);
    Bounds bar=display_controls(body,0);
    displays.message=NULL;
    if(mode_click(bar,x,y))return 1;
    for(unsigned i=0;i<displays.count;i++)if(contains(map.tile[i],x,y)){
        display_select(i);
        if(map.active>1&&display_independent(displays.list+i)){
            desk.grab_x=x;desk.grab_y=y;desk.drag=DRAG_MONITOR;
            displays.x=displays.y=0;
        }
        return 1;
    }
    static const uint8_t shortcut[DISP_BUTTONS]={HID_R,HID_M,HID_MINUS,HID_EQUAL};
    for(int i=0;i<DISP_BUTTONS;i++)if(contains(button_rect(i==DISP_DETECT?body:bar,display_buttons[i]),x,y)){
        display_key(shortcut[i],0);return 1;
    }
    return 0;
}
static void display_tile(const DisplayMap *map,unsigned i){
    const UiMonitor *m=displays.list+i;
    Bounds t=map->tile[i];
    int selected=i==displays.selected,lit=display_independent(m);
    if(selected&&desk.drag==DRAG_MONITOR){
        t.x=clamp_value(t.x+displays.x,map->area.x,map->area.x+map->area.w-t.w);
        t.y=clamp_value(t.y+displays.y,map->area.y,map->area.y+map->area.h-t.h);
    }
    // Physical insets keep all four edges visible at fractional UI scales.
    int l=dx(t.x)+1,top=dy(t.y)+1,w=dx(t.x+t.w)-l-1,h=dy(t.y+t.h)-top-1;
    int edge=clamp_value(px(selected?3:1),1,6);
    unsigned frame=selected?DESK_ACCENT:lit?DESK_DIM:DESK_EDGE;
    emit_op(l,top,w,h,FILL,0,display_color(frame));
    emit_op(l+edge,top+edge,w-2*edge,h-2*edge,FILL,0,display_color(selected?DESK_SEL:DESK_BAR));
    if(t.w<14||t.h<14)return;
    char tag[12];number(tag,i+1);
    int size=clamp_value((t.w<t.h?t.w:t.h)/2,12,36);
    int cx=t.x+t.w/2,cy=t.y+t.h/2;
    label(cx-size/4,cy+size/3,t.x+t.w,size,selected?DESK_ACCENT:lit?FG:DESK_DIM,tag);
    if(m->primary&&t.h>=98&&t.w>=72)label(cx-17,t.y+t.h-12,t.x+t.w,15,DESK_ACCENT,"Main");
    else if(m->primary&&t.h>=48&&t.w>=42)box(cx-16,t.y+t.h-11,32,3,DESK_ACCENT);
}
static void display_button(Bounds bar,unsigned id,const char *s,int enabled){
    Button spec=display_buttons[id];
    if(enabled)paint_button(bar,spec,s,0);
    else{
        Bounds b=button_rect(bar,spec);
        label(b.x+10,b.y+19,b.x+b.w,16,DESK_DIM,s);
    }
}
static void draw_displays(Bounds body){
    DisplayMap map=display_map(body);
    Bounds bar=display_controls(body,0);
    int x=bar.x,y=bar.y,end=x+body.w;
    const UiMonitor *m=displays.count?displays.list+displays.selected:NULL;
    char text[96],*p;
    if(!timing.remaining)paint_button(body,display_buttons[DISP_DETECT],"Detect",0);
    box(x,body.y,body.w,map.area.h,0x0c1120);
    for(unsigned i=0;i<displays.count;i++)if(i!=displays.selected)display_tile(&map,i);
    if(m){
        display_tile(&map,displays.selected);
        p=number(text,displays.selected+1);
        p=append_text(append_text(p,"   "),m->name);
        append_text(append_text(p,"   /   "),display_role(m));
        label(x,y+27,end-242,17,FG,text);
        display_mode(text,m);label(end-235,y+27,end,16,DESK_DIM,text);
    }else label(x+20,body.y+map.area.h/2+6,end,18,DESK_DIM,"No displays detected");
    draw_modes(bar);
    if(timing.remaining)return;
    display_button(bar,DISP_MAKE,m&&m->primary?"Main display":"Make primary",m&&!m->primary&&m->selectable);
    label(x+166,y+63,x+220,16,DESK_DIM,"Scale");
    display_button(bar,DISP_SMALLER,"-",display_scale_ok(display_step(-25)));
    append_text(number(text,desktop_view.w/16),"%");
    label(x+261,y+63,x+310,16,FG,text);
    display_button(bar,DISP_BIGGER,"+",display_scale_ok(display_step(25)));
    number(append_text(number(append_text(text,"Desktop   "),screen.width)," x "),screen.height);
    label(x+356,y+63,end,15,DESK_DIM,text);
}
static const char *display_help(void){
    if(displays.message)return displays.message;
    if(timing.remaining)return "K  Keep     Esc  Revert     No response restores the previous mode.";
    if(desk.drag==DRAG_MONITOR)return "Drop beside another display to align edges. Esc cancels.";
    if(displays.count&&!displays.list[displays.selected].active)
        return "Detected without an active desktop. Select an independent display to arrange it.";
    if(displays.count&&displays.list[displays.selected].mirrored)
        return "This output mirrors another display. Only independent displays can be arranged.";
    if(timing.count>1)return "V  Resolution     H  Refresh     Shift  Reverse     Enter  Apply     Drag to arrange     M  Main";
    return "Drag to arrange     Left / Right  Select     Shift + arrows  Move     M  Main     R  Detect     - / +  Scale";
}
