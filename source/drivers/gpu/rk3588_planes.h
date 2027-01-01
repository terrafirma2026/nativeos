// A scanout is either allocated by Native or reserved at handoff.
// Validate the original firmware ranges once, even on boards without RGA.
static Display rk_boot_plane[BOARD_OUTPUTS];
static void rk_planes(const void *dt,const Display *first,const Display *second){
    const Display *planes[]={first,second};
    for(unsigned i=0;i<2;i++){
        const Display *d=planes[i];
        uintptr_t a=(uintptr_t)d->pixels;
        uint64_t n=(uint64_t)d->height*d->pitch*4;
        rk_boot_plane[i]=dma_range32(d->pixels,n)&&tree_ram_span(dt,a,a+n)?*d:(Display){0};
    }
}
int rk_plane(const Display *d){
    uint64_t bytes=(uint64_t)d->pitch*d->height*4;
    if(!dma_range32(d->pixels,bytes)||((uintptr_t)d->pixels&3)||
       !display_geometry(d->width,d->height,d->pitch,bytes))return 0;
    if(arm_dma_window(d->pixels,bytes))return 1;
    for(unsigned i=0;i<BOARD_OUTPUTS;i++)if(display_same(d,rk_boot_plane+i))return 2;
    return 0;
}
