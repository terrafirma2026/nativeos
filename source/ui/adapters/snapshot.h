// Export a top-down BGR frame without copying the image. The first 64
// bytes of the allocation are reserved for a header and alignment.
static void bmp_field(uint8_t *p,uint32_t value){
    for(unsigned i=0;i<4;i++)p[i]=value>>(8*i);
}
const char *board_snapshot(int save){
    if(!save)return board_grab(dma_pages);
    unsigned w,h;
    uint8_t *base=board_frame(&w,&h,save<0);
    if(!base)return "No completed frame";
    if(save>0){
        if(!ws_idle())return "Workspace busy";
        unsigned bytes=w*h*3;
        memset(base,0,64);
        base[0]='B';base[1]='M';
        bmp_field(base+2,64+bytes);base[10]=64;base[14]=40;
        bmp_field(base+18,w);bmp_field(base+22,0u-h);
        base[26]=1;base[28]=24;bmp_field(base+34,bytes);
        int n=file_transfer("/workspace/HDMI.bmp",2|8|32,base,64+bytes);
        if(n==FILE_NO_HANDLE)return "Cannot create /workspace/HDMI.bmp. Check for an existing file";
        if(n!=(int)(bytes+64))return "Incomplete HDMI.bmp. Frame retained";
    }
    pages_put((uintptr_t)(save<0?base:board_frame(&w,&h,1)));
    return save>0?"Saved /workspace/HDMI.bmp":"Frame discarded";
}
