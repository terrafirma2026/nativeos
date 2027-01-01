// QEMU Standard VGA. BAR0 is dedicated VRAM. BAR2 exposes the Bochs
// DISPI registers as 16-bit words. Discovery never changes the mode.
// https://www.qemu.org/docs/master/specs/standard-vga.html
enum {
    BGA_ID=0,BGA_WIDTH=1,BGA_HEIGHT=2,BGA_BPP=3,BGA_ENABLE=4,
    BGA_PITCH=6,BGA_ROWS=7,BGA_X=8,BGA_Y=9,BGA_MEMORY_64K=10
};
static volatile uint16_t *bochs_y;
static uint16_t bochs_rows;
static Display bochs_boot;
static uint64_t bochs_bytes;

static int bochs_start(Device *d,uint64_t *distance){
    bochs_y=NULL;
    if(!d||!distance||!d->assigned||d->id!=0x11111234||
       (d->class_rev>>8!=0x030000&&d->class_rev>>8!=0x038000)||
       (d->bar[0]&15)!=8||(d->bar[2]&15)||d->length[2]!=4096||
       !(pci_read(d->key,4)&2))return 0;
    uint64_t vram=pci_base(d,0),mmio=pci_base(d,2);
    if(vram<0x100000||vram!=(uintptr_t)screen.pixels||mmio<0x100000||
       ((mmio|vram)&4095)||!display_mapping(mmio,4096,1)||
       (mmio>=vram&&mmio-vram<d->length[0]))return 0;
    if(!screen.width||!screen.height||screen.red_first||screen.pitch<screen.width||
       screen.pitch>16000||screen.height>12000)return 0;
    if((d->class_rev&255)>=2){
        volatile uint32_t *ext=(volatile uint32_t *)(uintptr_t)(mmio+0x600);
        if(ext[0]<8||ext[1]!=0x1e1e1e1e)return 0;
    }
    volatile uint16_t *regs=(volatile uint16_t *)(uintptr_t)(mmio+0x500);
    uint16_t id=regs[BGA_ID];
    // Check for a live linear framebuffer, with capability-query mode off.
    if(id<0xb0c0||id>0xb0c5||(regs[BGA_ENABLE]&0x43)!=0x41||
       regs[BGA_WIDTH]!=screen.width||regs[BGA_HEIGHT]!=screen.height||
       regs[BGA_PITCH]!=screen.pitch||regs[BGA_BPP]!=32||
       regs[BGA_X]||regs[BGA_Y])return 0;
    uint64_t bytes=(uint64_t)screen.pitch*screen.height*4;
    uint64_t capacity=(uint64_t)regs[BGA_MEMORY_64K]<<16;
    if(capacity>d->length[0]||bytes*2>capacity||regs[BGA_ROWS]<2*screen.height||
       !display_mapping(vram,bytes,0))return 0;
    *distance=bytes;
    bochs_boot=screen;bochs_bytes=capacity;
    bochs_rows=screen.height;
    bochs_y=regs+BGA_Y;
    return 1;
}

static int bochs_matches(const Display *m,unsigned page){
    if(!bochs_y||page>1)return 0;
    volatile uint16_t *r=bochs_y-BGA_Y;
    return (r[BGA_ENABLE]&0x43)==0x41&&r[BGA_BPP]==32&&
        r[BGA_WIDTH]==m->width&&r[BGA_HEIGHT]==m->height&&
        r[BGA_PITCH]==m->pitch&&r[BGA_ROWS]>=2*m->height&&
        !r[BGA_X]&&r[BGA_Y]==page*m->height&&
        ((uint64_t)r[BGA_MEMORY_64K]<<16)==bochs_bytes;
}
// The original page may use a private WC mapping. Check extensions
// independently so a mode crossing its boundary remains usable.
static int bochs_fits(const Display *m){
    if(!bochs_y||m->pixels!=bochs_boot.pixels||m->red_first||m->width<640||
       m->width>m->pitch||m->pitch>16000||(m->width&7)||m->height<360||m->height>12000)return 0;
    uint64_t bytes=(uint64_t)m->pitch*m->height*8;
    uint64_t first=(uint64_t)bochs_boot.pitch*bochs_boot.height*4;
    return bytes<=bochs_bytes&&(bytes<=first||display_mapping((uintptr_t)m->pixels+first,bytes-first,0));
}
static int bochs_program(const Display *m){
    if(!bochs_fits(m))return 0;
    volatile uint16_t *r=bochs_y-BGA_Y;
    __asm__ volatile("sfence":::"memory");
    r[BGA_ENABLE]=0;
    r[BGA_WIDTH]=m->width;r[BGA_HEIGHT]=m->height;
    r[BGA_BPP]=32;
    r[BGA_ENABLE]=0xc1; // linear framebuffer, preserve VRAM
    r[BGA_PITCH]=m->pitch;
    r[BGA_X]=0;r[BGA_Y]=0;
    if(!bochs_matches(m,0))return 0;
    bochs_rows=m->height;
    return 1;
}

// The compositor has fenced its framebuffer stores. Panning changes
// scanout immediately in QEMU, without requiring a vblank interrupt.
static int bochs_present(unsigned page){
    if(!bochs_y||page>1)return 0;
    uint16_t offset=page?bochs_rows:0;
    *bochs_y=offset;
    return *bochs_y==offset;
}
