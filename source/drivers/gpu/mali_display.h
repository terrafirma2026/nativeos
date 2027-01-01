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
