unsigned arm_mali_font(const uint8_t **data){
    *data=hinted_ink;
    return sizeof hinted_ink;
}
// Only map stable, registered scanouts. A new display can participate in
// the next session. An existing slot may change position without remapping.
unsigned arm_mali_views(Display *views,unsigned key){
    unsigned mask=0;
    for(unsigned i=0;i<gpu_count;i++){
        Display d=gpu_fb[i].mode;
        uint64_t bytes=(uint64_t)d.pitch*d.height*4;
        int plane=rk_plane(&d);
        if(!plane||d.pitch>16384||!dma_span32(d.pixels,bytes)||bytes>0x4000000||
           (plane==2&&(bytes&4095))||!dma_access(key,d.pixels,bytes))continue;
        views[i]=d;
        mask|=1u<<i;
    }
    return mask;
}
// Reserve the first command for a uniform backdrop. Only commit the
// batch if every visible glyph is independent and uses the hinted atlas.
static unsigned mali_text(const SceneList *s,Damage r,const GpuHead *head,unsigned slot,
                          MaliDraw *draw,unsigned room,unsigned *budget){
    if(room<2||r.w<32||r.h<8)return 0;
    TileCursor c={s->nlayers,0};
    unsigned n=1;
    const DrawOp *wash=NULL,*op;
    while((op=tile_next(s,r,&c,budget))){
        if(op->kind==FILL){
            if(n==1||!tile_covered(r,op))return 0;
            unsigned bg=wash?tint(op->ink,wash->ink,wash->arg):op->ink;
            if(bg>>24)return 0; // transparent samples must preserve byte four
            draw[0]=(MaliDraw){slot,r.x-head->x,r.y-head->y,r.w,r.h,bg,0,0,0};
            for(unsigned i=1;i<n;i++)draw[i].bg=bg;
            return n;
        }
        if(op->kind==BLEND&&!wash&&tile_covered(r,op)){wash=op;continue;}
        unsigned em=op->arg>>7,id=op->arg&127;
        if(wash||op->kind!=LETTER||n==room||em<11||em>14||id>=96)return 0;
        const Glyph *g=glyph_face(id,em);
        if(g->w!=op->w||g->h!=op->h)return 0;
        int x=op->x>r.x?op->x:r.x,y=op->y>r.y?op->y:r.y;
        int end=op->x+g->w,bottom=op->y+g->h;
        if(end>r.x+r.w)end=r.x+r.w;
        if(bottom>r.y+r.h)bottom=r.y+r.h;
        Damage a={x-head->x,y-head->y,end-x,bottom-y};
        for(unsigned i=1;i<n;i++){
            const MaliDraw *b=draw+i;
            if(overlaps(a,(Damage){b->x,b->y,b->w,b->h}))return 0;
        }
        unsigned at=g->at+(y-op->y)*g->w+x-op->x;
        draw[n++]=(MaliDraw){slot,a.x,a.y,a.w,a.h,op->ink,0,at,g->w};
    }
    return 0;
}
static int mali_frame_done(void *ctx,Engine *turn){
    (void)ctx;(void)turn;
    // Board IRQ dispatch and its one-shot deadline own completion.
    if(mali_frames==2)return IO_PENDING;
    return mali_frames<0?IO_FAILED:IO_DONE;
}
static int mali_stopped(void *ctx,Engine *turn){
    (void)ctx;(void)turn;
    return board_mali_active()?IO_PENDING:IO_DONE;
}
static void rk_graphics_close(void){
    if(board_mali_active()){
        board_mali_stop();
        io_await(mali_stopped,NULL,&mali_frames);
    }
    rga_close();
}
