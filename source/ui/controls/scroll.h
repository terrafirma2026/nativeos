// A vertical viewport in whole rows. Drawing, pointer capture and page
// navigation share the same range, including after a window resize.
typedef struct {
    Bounds track;
    int *position;
    int rows,limit,top,thumb,travel,reverse;
    unsigned long long *auto_deadline;
} Scroll;

static Scroll scroll_rows(Bounds window,int y,int pitch,int rows,int count,int *position,int reverse){
    int height=rows*pitch,max=count>rows?count-rows:0;
    *position=clamp_value(*position,0,max);
    int top=reverse?max-*position:*position;
    int thumb=max?clamp_value((int)((int64_t)height*rows/count),18,height):height;
    return (Scroll){{window.x+window.w-24,y,18,height},position,
                    rows,max,top,thumb,height-thumb,reverse,NULL};
}
static int scroll_thumb(Scroll s){
    return s.track.y+(s.limit?(int)(((int64_t)s.travel*s.top+s.limit/2)/s.limit):0);
}
static void scroll_draw(Scroll s){
    if(!s.limit)return;
    box(s.track.x+6,s.track.y,6,s.track.h,DESK_EDGE);
    box(s.track.x+5,scroll_thumb(s),8,s.thumb,DESK_DIM);
}
static void scroll_to(Scroll s,int top){
    if(!s.position)return;
    if(s.auto_deadline)*s.auto_deadline=0;
    top=clamp_value(top,0,s.limit);
    *s.position=s.reverse?s.limit-top:top;
}
// A list moves its selection. Text and previews move the viewport itself.
static int row_key(int key,int at,int rows,int last){
    switch(key){
    case HID_HOME:return 0;
    case HID_END:return last;
    case HID_PAGE_UP:at-=rows;break;
    case HID_PAGE_DOWN:at+=rows;break;
    case HID_UP:at--;break;
    case HID_DOWN:at++;break;
    default:return -1;
    }
    return clamp_value(at,0,last);
}
// Start, desktop icons and Settings wrap from the last item to the first.
static int cycle_row(int *pos,int count,int key,int mods){
    if(key==HID_HOME)*pos=0;
    else if(key==HID_END)*pos=count-1;
    else if(key==HID_UP||key==HID_DOWN||key==HID_TAB){
        int back=key==HID_UP||(key==HID_TAB&&(mods&MOD_SHIFT));
        *pos=*pos<0?(back?count-1:0):(*pos+(back?count-1:1))%count;
    }else return 0;
    return 1;
}
static int reveal_row(int top,int row,int rows){
    return clamp_value(top,row-rows+1,row);
}
static int scroll_key(Scroll s,int key){
    int at=row_key(key,s.top,s.rows,s.limit);
    if(at<0)return 0;
    scroll_to(s,at);
    return 1;
}
static int scroll_press(Scroll s,int id,int x,int y){
    if(!s.limit||!contains(s.track,x,y))return 0;
    if(s.auto_deadline)*s.auto_deadline=0;
    int delta=y-scroll_thumb(s);
    if(delta<0||delta>=s.thumb)scroll_to(s,s.top+(delta<0?-s.rows:s.rows));
    else{
        desk.drag=DRAG_SCROLL;desk.owner=id;desk.grab_y=delta;
    }
    return 1;
}
static void scroll_drag(Scroll s,int y){
    if(!s.travel){desk.drag=DRAG_NONE;return;}
    int at=clamp_value(y-desk.grab_y-s.track.y,0,s.travel);
    scroll_to(s,(int)(((int64_t)at*s.limit+s.travel/2)/s.travel));
}
