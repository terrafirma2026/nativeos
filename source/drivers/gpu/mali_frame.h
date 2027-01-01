// Desktop submission runs on the foreground core. Keep the command
// processor resident between frames and wake its stream on doorbell 1.
_Static_assert(VA_ARGS+16*MALI_FILLS<=VA_DEST,"uniform page capacity");
_Static_assert((32+5*MALI_FILLS)*8<4096,"single frame ring capacity");
int board_mali_active(void){return mali.fw.queue.targets&&mali.due;}
const char *board_mali_stop(void){
    MaliQueue *q=&mali.fw.queue;
    if(!q->targets||!mali.due)return "Mali desktop inactive";
    if(mali_access()){mali.event=MALI_FAULT;return "Mali power unavailable";}
    q->stopping=1;
    if(mali.phase==MALI_READY)mali_terminate(&mali);
    return "Stopping Mali desktop";
}
int board_mali_submit(const MaliFill *fills,unsigned n){
    MaliQueue *q=&mali.fw.queue;
    if(!fills||!n||n>MALI_FILLS||mali.phase!=MALI_READY||mali.event||q->stopping)return 0;
    if(mali_access()){mali.event=MALI_FAULT;return 0;}
    // Six setup words, seven grid constants, five words per dispatch,
    // three cache commands, five fence words and up to seven NOPs.
    uint64_t words[32+5*MALI_FILLS];
    uint64_t *p=valhall_begin(words,VA_SPD+32);
    *p++=(2ull<<56)|(9ull<<48)|(2u<<24); // two 64-bit uniforms
    *p++=(2ull<<56)|(32ull<<48);
    *p++=(2ull<<56)|(33ull<<48)|(1u<<31); // merge 1x1 groups
    for(unsigned r=34;r<=36;r++)*p++=(2ull<<56)|((uint64_t)r<<48);
    *p++=(2ull<<56)|(39ull<<48)|1;
    volatile uint32_t *args=q->pixels-(VA_DEST-VA_ARGS)/4;
    for(unsigned i=0;i<n;i++){
        const MaliFill *f=fills+i;
        if(f->slot>=BOARD_OUTPUTS||!(q->targets&(1u<<f->slot)))return 0;
        const Display *d=q->views+f->slot;
        if(!f->w||f->w>d->width||f->x>d->width-f->w||
           !f->h||f->h>d->height||f->y>d->height-f->h)return 0;
        args[4*i]=valhall_plane(f->slot)+4*(f->y*d->pitch+f->x);
        args[4*i+1]=4*d->pitch;
        args[4*i+2]=f->ink;
        *p++=(2ull<<56)|(8ull<<48)|(VA_ARGS+i*16);
        *p++=(2ull<<56)|(37ull<<48)|f->w;
        *p++=(2ull<<56)|(38ull<<48)|f->h;
        *p++=(4ull<<56)|(f->w<256?f->w:256); // split along X
        *p++=(3ull<<56)|(2<<16);
    }
    csf_publish(q,words,valhall_end(p));
    mali.phase=MALI_RUN;
    mali.due=arm_ticks()+(hz+9)/10;
    mali_frames=2;
    write32(mali.base+0x90000,1);
    return 1;
}
