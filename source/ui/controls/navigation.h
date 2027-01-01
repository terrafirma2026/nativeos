// One navigation strip and sidebar, shared bounds for drawing and clicks.
// A page describes its location and rows. Only the page interprets actions.
enum { NAV_REFRESH=NAV_PATH+1, NAV_DESKTOP };
typedef struct {
    const char *action;
    int icon,rows;
    void (*location)(char *);
    int (*row)(int,char *,int *);
    void (*select)(int);
    void (*button)(int);
    int (*enabled)(int);
} NavPane;
enum { NAV_TITLE=72 };
static int nav_rows(const NavPane *pane,Bounds b){
    return clamp_value((b.h-CONTENT_Y-30-SIDE_TOP)/SIDE_STEP,0,pane->rows);
}
// Pixel-aligned glyphs at the same integer density as desktop text. Use
// one arrow for all directions, emitting a single fill per contiguous run.
static void nav_icon(Bounds r,int icon,unsigned color){
    static const uint16_t glyph[][13]={
        {0x0080,0x0180,0x0300,0x0600,0x0c00,0x1fff,0x1fff,0x0c00,0x0600,0x0300,0x0180,0x0080,0x0000},
        {0x0000,0x01f0,0x0619,0x0407,0x0807,0x080f,0x0800,0x0800,0x0802,0x0406,0x060c,0x01f0,0x0000},
        {0x0000,0x1fff,0x1001,0x1001,0x1001,0x1001,0x1001,0x1001,0x1fff,0x00e0,0x00e0,0x03f8,0x0000}
    };
    int u=clamp_value((px(16)+6)/12,1,4);
    int x=(dx(r.x)+dx(r.x+r.w)-13*u)/2,y=(dy(r.y)+dy(r.y+r.h)-13*u)/2;
    const uint16_t *rows=glyph[icon==NAV_REFRESH?1:icon==NAV_DESKTOP?2:0];
    for(int j=0;j<13;j++){
        for(int i=0;i<13;){
            if(!(rows[j]&(4096>>i))){i++;continue;}
            int start=i++;
            while(i<13&&(rows[j]&(4096>>i)))i++;
            int a=icon==NAV_NEXT?13-i:start,len=i-start;
            if(icon==NAV_UP)emit_op(x+j*u,y+a*u,u,len*u,FILL,0,display_color(color));
            else emit_op(x+a*u,y+j*u,len*u,u,FILL,0,display_color(color));
        }
    }
}
// Preserve the destination on narrow windows, using actual glyph advances.
static const char *nav_fit(char *path,int width){
    int em=px(16),room=(width-2)*64;
    unsigned n=str_count(path);
    while(n){
        int step=edit_advance(path[n-1],em);
        if(step>room)break;
        room-=step;n--;
    }
    if(n){
        int dots=3*edit_advance('.',em);
        while(path[n]&&(n<3||room<dots))room+=edit_advance(path[n++],em);
        if(n<3||room<dots)return "";
        n-=3;path[n]=path[n+1]=path[n+2]='.';
    }
    return path+n;
}
static void nav_draw(const NavPane *pane,Bounds b,int focus){
    char path[PATH_CAP+8],name[NAV_TITLE];
    pane->location(path);
    int hover=focus&&panel.pointer&&!desk.menu&&!desk.drag?
        nav_at(b,grid_x(panel.mx),grid_y(panel.my)):-1;
    begin_layer();
    box(b.x,b.y+APP_TOP,b.w,NAV_H,DESK_BAR);
    box(b.x,b.y+CONTENT_Y-1,b.w,1,DESK_EDGE);
    for(int i=0;i<NAV_BUTTONS;i++){
        Bounds r=button_rect(b,nav_buttons[i]);
        int enabled=pane->enabled(i);
        if(hover==i&&enabled)box(r.x,r.y,r.w,r.h,DESK_SEL);
        if(i==NAV_ACTION){
            label(r.x+34,r.y+19,r.x+r.w-2,16,FG,pane->action);
            r.w=34;
        }
        nav_icon(r,i==NAV_ACTION?pane->icon:i,enabled?FG:0x65738f);
    }
    Bounds field=nav_field(b);
    int left=dx(field.x),top=dy(field.y),w=dx(field.x+field.w)-left,h=dy(field.y+field.h)-top;
    unsigned edge=hover==NAV_PATH&&pane->enabled(NAV_PATH)?0x8299be:0x455370;
    emit_op(left,top,w,h,FILL,0,display_color(edge));
    emit_op(left+1,top+1,w-2,h-2,FILL,0,display_color(DESK_BG));
    int x=field.x+14,end=field.x+field.w-10;
    label(x,field.y+19,end,16,FG,nav_fit(path,dx(end)-dx(x)));
    // A toolbar hover must not invalidate the entire list underneath it.
    begin_layer();
    box(b.x,b.y+CONTENT_Y,SIDE,b.h-CONTENT_Y-30,0x151c30);
    box(b.x+SIDE-1,b.y+CONTENT_Y,1,b.h-CONTENT_Y-30,DESK_EDGE);
    for(int i=0;i<nav_rows(pane,b);i++){
        int selected=0;
        if(!pane->row(i,name,&selected))break;
        Bounds r=side_rect(b,i,SIDE_STEP);
        side_button(r.x,r.y,name,selected);
    }
}
static int nav_click(const NavPane *pane,Bounds b,int x,int y){
    if(y<b.y+CONTENT_Y){
        int action=nav_at(b,x,y);
        if(action>=0&&pane->enabled(action))pane->button(action);
        return 1;
    }
    if(x>=b.x+SIDE)return 0;
    int i=side_at(b,x,y,SIDE_STEP,nav_rows(pane,b));
    if(i>=0)pane->select(i);
    return 1;
}
