// Motion without a UI change reuses the scene on the target scanout page.
// Leave its final layer untouched until every strip has been submitted.
enum { POINTER_ONLY=2 };
static DrawOp moving;
static int pages_match;
static void motion_base(const void *unused,unsigned x,unsigned y,unsigned n,uint32_t *row){
    (void)unused;
    raster_layers(recording,recording->nlayers-1,x,y,n,row);
}
static void motion_span(const void *source,unsigned x,unsigned y,unsigned n,uint32_t *row){
    const DrawOp *op=source;
    if(y-(unsigned)op->y>=(unsigned)op->h)return;
    int l=(int)x>op->x?(int)x:op->x;
    int r=(int)(x+n)<op->x+op->w?(int)(x+n):op->x+op->w;
    if(l<r)pointer_span(op,l,y,r-l,row+(l-x));
}
static int motion_start(void){
    if(!panel_valid||!surface->valid||!panel.pointer||panel.buttons||desk.drag)return 0;
    const SceneList *front=canvas_visible(),*back=canvas_previous();
    unsigned n=front->nlayers;
    if(!n||n!=back->nlayers||!front->used||!back->used||
       front->layers[n-1].count!=1||back->layers[n-1].count!=1||
       (unsigned)panel.mx>=screen.width||(unsigned)panel.my>=screen.height||
       (surface->scratch&&surface->initialized!=3))return 0;
    const DrawOp *p=front->ops+front->used-1,*q=back->ops+back->used-1;
    if(p->kind!=POINTER||q->kind!=POINTER||p->ink!=display_color(FG)||q->ink!=p->ink)return 0;
    int id=foreground();
    if(!desk.menu&&id>=0&&apps[id].nav){
        Bounds b=desk.windows[id].b;
        if(nav_at(b,grid_x(p->x),grid_y(p->y))!=nav_at(b,grid_x(panel.mx),grid_y(panel.my)))return 0;
    }
    // After a window change the other page may still have older contents.
    if(surface->scratch&&!pages_match){
        for(unsigned i=0;i<n-1;i++)if(!layer_matches(front,back,i))return 0;
        pages_match=1;
    }
    recording=surface->pages[surface->front^(surface->scratch!=NULL)];
    moving=*q;moving.x=panel.mx;moving.y=panel.my;
    surface->dirty[0]=back->layers[n-1].bounds;
    frame_work.count=add_damage(1,(Damage){moving.x,moving.y,moving.w,moving.h},1);
    return 1;
}
static int motion_continue(void){
    DrawOp *old=recording->ops+recording->used-1;
    if(!compose_layers(&surface->strips,surface->base,motion_base,motion_span,old,&moving,
                      surface->dirty,frame_work.count,live_frames?&frame_work.cursor:NULL))return -1;
    *old=moving;
    recording->layers[recording->nlayers-1].bounds=(Damage){moving.x,moving.y,moving.w,moving.h};
    if(surface->scratch)surface->front^=1;
    return 1;
}
