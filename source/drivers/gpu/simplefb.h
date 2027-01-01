// Use the scanout reserved and configured by the firmware.
static Display simplefb(const void *dt){
    int n=-1;
    while((n=fdt_node_offset_by_compatible(dt,n,"simple-framebuffer"))>=0){
        if(!enabled_node(dt,n))continue;
        uint64_t size=0;
        uintptr_t base=reg_range(dt,n,0,&size);
        if(!base||(base&3)||base>=(1ULL<<36)||size>(1ULL<<36)-base||
           (base<ARM_DMA_END&&base+size>ARM_RAM_BASE))continue;
        unsigned w=prop(dt,n,"width"),h=prop(dt,n,"height"),stride=prop(dt,n,"stride");
        if((stride&3)||!display_geometry(w,h,stride/4,size))continue;
        int rgb=match(dt,n,"format","x8b8g8r8")||match(dt,n,"format","a8b8g8r8");
        if(rgb||match(dt,n,"format","x8r8g8b8")||match(dt,n,"format","a8r8g8b8"))
            return (Display){(uint32_t *)base,w,h,stride/4,rgb};
    }
    return (Display){0};
}
