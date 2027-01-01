// The topology snapshot is fixed until the current frame has finished.
// Only active, independent scanouts own pixels in the virtual desktop.
typedef struct {
    UiMonitor monitors[DISPLAY_MAX];
    unsigned index[DISPLAY_MAX],count;
} MonitorList;
static MonitorList connected;
static unsigned monitor_revision;
static unsigned ui_display_revision(void){return monitor_revision;}
static unsigned ui_monitors(UiMonitor *out){
    for(unsigned i=0;i<connected.count;i++)out[i]=connected.monitors[i];
    return connected.count;
}
static int ui_primary_rect(Damage *out){
    if(!outputs.count)return 0;
    const GpuHead *o=outputs.heads+outputs.primary;
    *out=(Damage){o->x,o->y,o->fb.width,o->fb.height};
    return 1;
}
static int build_layout(const MonitorList *list,const UiMonitor *request,unsigned count,
                        GpuHead *out,unsigned *main_index,int *width,int *height){
    if(!count||count>DISPLAY_MAX||count!=list->count)return 0;
    int left=0,top=0,right=0,bottom=0;
    const UiMonitor *placed[DISPLAY_MAX];
    unsigned used=0,primary=0,surfaces=0,edges[DISPLAY_MAX]={0};
    for(unsigned i=0;i<count;i++){
        const UiMonitor *m=list->monitors+i,*p=request+i;
        if(m->id!=p->id||m->width!=p->width||m->height!=p->height||
           (p->primary&&!m->selectable))return 0;
        if(!display_independent(m)){
            if(p->primary||(m->active&&!m->mirrored))return 0;
            continue;
        }
        unsigned slot=list->index[i];
        if(slot>=gpu_count||(surfaces&(1u<<slot)))return 0;
        surfaces|=1u<<slot;
        Display mode=gpu_fb[slot].mode;
        if(m->width!=mode.width||m->height!=mode.height||
           mode.red_first!=gpu_fb[0].mode.red_first||
           p->x< -DISPLAY_LIMIT||p->x>DISPLAY_LIMIT||p->y< -DISPLAY_LIMIT||p->y>DISPLAY_LIMIT)return 0;
        if(p->primary){
            if(primary||p->x||p->y)return 0;
            primary=1u<<used;
            *main_index=used;
        }
        int x=p->x,y=p->y,r=x+(int)m->width,b=y+(int)m->height;
        if(x<left)left=x;
        if(y<top)top=y;
        if(r>right)right=r;
        if(b>bottom)bottom=b;
        for(unsigned j=0;j<used;j++){
            const UiMonitor *q=placed[j];
            int u=q->x+(int)q->width,v=q->y+(int)q->height;
            int horiz=x<u&&r>q->x,vert=y<v&&b>q->y;
            if(horiz&&vert)return 0;
            if((vert&&(x==u||r==q->x))||(horiz&&(y==v||b==q->y))){
                edges[j]|=1u<<used;edges[used]|=1u<<j;
            }
        }
        placed[used]=p;
        out[used++]=(GpuHead){.fb=mode};
    }
    // A disconnected island or a diagonal-only contact strands the pointer.
    unsigned reached=primary;
    for(unsigned n=0;n<used;n++){
        unsigned prev=reached;
        for(unsigned i=0;i<used;i++)if(reached&(1u<<i))reached|=edges[i];
        if(prev==reached)break;
    }
    if(!primary||reached!=(1u<<used)-1||right-left>DISPLAY_LIMIT||bottom-top>DISPLAY_LIMIT)return 0;
    for(unsigned i=0;i<used;i++){
        out[i].x=placed[i]->x-left;out[i].y=placed[i]->y-top;
    }
    *width=right-left;*height=bottom-top;
    return (int)used;
}
static int apply_layout(MonitorList *list,const UiMonitor *proposed,unsigned count){
    GpuHead heads[DISPLAY_MAX];unsigned primary=0;
    int w,h,n=build_layout(list,proposed,count,heads,&primary,&w,&h);
    if(!n)return 0;
    for(unsigned i=0;i<count;i++){
        UiMonitor *m=list->monitors+i;
        m->x=proposed[i].x;m->y=proposed[i].y;m->primary=proposed[i].primary;
    }
    for(int i=0;i<n;i++)outputs.heads[i]=heads[i];
    outputs.primary=primary;outputs.count=n;
    screen=heads[primary].fb;
    screen.width=w;screen.height=h;
    connected=*list;
    monitor_revision++;
    return 1;
}
// Place newly detected surfaces left to right, starting at the primary.
// After wrapping, rest each tile against the lowest overlapping edge.
static inline int default_layout(MonitorList *list){
    unsigned preferred=0,n=0,main=0,boot=0;
    for(unsigned i=0;i<connected.count;i++)
        if(connected.monitors[i].primary)preferred=connected.monitors[i].id;
    UiMonitor *order[DISPLAY_MAX];
    for(unsigned i=0;i<list->count;i++){
        UiMonitor *m=list->monitors+i;
        if(!display_independent(m))continue;
        if(m->id==preferred)main=n;
        if(!list->index[i])boot=n;
        order[n++]=m;
    }
    if(!n)return 0;
    if(order[main]->id!=preferred)main=boot;
    UiMonitor *first=order[main];
    for(unsigned i=main;i;i--)order[i]=order[i-1];
    order[0]=first;
    int x=0;
    for(unsigned i=0;i<n;i++){
        UiMonitor *m=order[i];
        int w=(int)m->width;
        if(x+w>DISPLAY_LIMIT)x=0;
        m->primary=!i;m->x=x;m->y=0;
        for(unsigned j=0;j<i;j++){
            const UiMonitor *q=order[j];
            int bottom=q->y+(int)q->height;
            if(q->x<x+w&&q->x+(int)q->width>x&&bottom>m->y)m->y=bottom;
        }
        x+=w;
    }
    return apply_layout(list,list->monitors,list->count);
}
