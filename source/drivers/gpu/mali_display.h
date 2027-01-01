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
// A blend or glyph needs a single known background. The nearest
// intersecting draw must be an opaque rectangle covering the whole clip.
static int mali_backdrop(const MaliDraw *draw,unsigned n,Damage a,unsigned *budget){
    while(n){
        if(!*budget)return -1;
        --*budget;
        const MaliDraw *b=draw+--n;
        if(!overlaps(a,(Damage){b->x,b->y,b->w,b->h}))continue;
        if(b->stride||b->x>(unsigned)a.x||b->y>(unsigned)a.y||
           b->x+b->w<(unsigned)(a.x+a.w)||b->y+b->h<(unsigned)(a.y+a.h))return -1;
        return n;
    }
    return -1;
}
// Stop at the first opaque backdrop, then replay the visible stack in
// paint order. No framebuffer reads, extra shaders or transient mappings.
static unsigned mali_layers(const SceneList *s,Damage r,const GpuHead *head,unsigned slot,
                            MaliDraw *draw,unsigned room,unsigned *budget){
    if(!room||r.w<32||r.h<8)return 0;
    const DrawOp *stack[MALI_DRAWS],*op;
    TileCursor c={s->nlayers,0};
    unsigned depth=0,n=0;
    do{
        if(depth==MALI_DRAWS||!(op=tile_next(s,r,&c,budget)))return 0;
        if(op->kind!=FILL&&op->kind!=BLEND&&op->kind!=LETTER)return 0;
        stack[depth++]=op;
    }while(op->kind!=FILL||!tile_covered(r,op));
    while(depth){
        op=stack[--depth];
        int x=op->x>r.x?op->x:r.x,y=op->y>r.y?op->y:r.y;
        int end=op->x+op->w,bottom=op->y+op->h;
        if(end>r.x+r.w)end=r.x+r.w;
        if(bottom>r.y+r.h)bottom=r.y+r.h;
        Damage a={x-head->x,y-head->y,end-x,bottom-y};
        MaliDraw d={slot,a.x,a.y,a.w,a.h,op->ink,0,0,0};
        if(op->kind!=FILL){
            int j=mali_backdrop(draw,n,a,budget);
            if(j<0)return 0;
            MaliDraw *b=draw+j;
            if(op->kind==BLEND){
                d.ink=tint(b->ink,op->ink,op->arg);
                // A wash over exactly one rectangle folds into its fill.
                if(b->w==d.w&&b->h==d.h){b->ink=d.ink;continue;}
            }else{
                unsigned em=op->arg>>7,id=op->arg&127;
                if(em<11||em>14||id>=96||b->ink>>24)return 0;
                const Glyph *g=glyph_face(id,em);
                if(g->w!=op->w||g->h!=op->h)return 0;
                d.bg=b->ink;
                d.offset=g->at+(y-op->y)*g->w+x-op->x;
                d.stride=g->w;
            }
        }
        if(n==room)return 0;
        draw[n++]=d;
    }
    return n;
}
static IoWork *mali_waiter;
void arm_mali_wake(void){io_signal(&mali_waiter);}
static int mali_frame_done(void *ctx,Engine *turn){
    (void)ctx;(void)turn;
    // Board IRQ dispatch and its one-shot deadline own completion.
    if(mali_frames==2){io_listen(&mali_waiter);return IO_PENDING;}
    return mali_frames<0?IO_FAILED:IO_DONE;
}
static int mali_stopped(void *ctx,Engine *turn){
    (void)ctx;(void)turn;
    if(!board_mali_active())return IO_DONE;
    io_listen(&mali_waiter);
    return IO_PENDING;
}
static void rk_graphics_close(void){
    if(board_mali_active()){
        board_mali_stop();
        io_await(mali_stopped,NULL,&mali_frames);
    }
    rga_close();
}
