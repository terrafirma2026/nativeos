// Valhall v10. A linear 32-bit copy uses one invocation per pixel.
// The code page is read-only and executable. Neither image is executable.
enum { VA_SOURCE=CSF_CODE+4096, VA_DEST=VA_SOURCE+4096,
       VA_SPD=VA_SOURCE+2688, VA_TSD=VA_SOURCE+2752, VA_ARGS=VA_SOURCE+3072,
       VA_FONT=VA_DEST+8192, VA_FILL=VA_SPD+32, VA_MASK=VA_TSD+64,
       VA_WIDTH=32, VA_HEIGHT=16, VA_SRC_PITCH=40, VA_DST_PITCH=48 };
_Static_assert(VA_SRC_PITCH>=VA_WIDTH&&VA_DST_PITCH>=VA_WIDTH&&
               VA_HEIGHT*VA_SRC_PITCH*4<=VA_SPD-VA_SOURCE&&VA_HEIGHT*VA_DST_PITCH<=1024&&
               VA_WIDTH%8==0&&VA_HEIGHT%4==0,"blit must fit two pages and whole workgroups");
static uint32_t valhall_pixel(unsigned x,unsigned y){
    return 0xff012345u^(x*0x00070301u)^(y*0x0001010fu);
}
// Emit IADD_IMM, IMUL, IADD_IMM and SHADDX for base + y*pitch + x*4.
// r60 and r61 are the global X and Y invocation IDs. Address pairs are
// r2:r3 and r4:r5. A row start must fit in the low 32 bits.
static void valhall_address(uint64_t *p,unsigned reg,uint32_t base,unsigned pitch){
    uint64_t rd=(uint64_t)reg<<40;
    p[0]=0x0110c000000000c0ull|((uint64_t)pitch<<10);
    p[1]=0x00a0c100000a003dull;
    p[2]=0x0110c00000000001ull|rd|((uint64_t)base<<8);
    p[3]=0x0110c100000000c0ull|rd;
    p[4]=0x01a3c00000273c00ull|rd|reg;
}
// Each registered plane gets a separate 64 MiB virtual slot. The AS1
// mappings stay fixed until the queue and command processor have stopped.
static uint64_t valhall_span(const Display *d){
    uint64_t n=(uint64_t)d->height*d->pitch*4;
    if(d->pitch>16384||n>0x4000000||!display_geometry(d->width,d->height,d->pitch,n)||
       !dma_span32(d->pixels,n))return 0;
    return n;
}
static unsigned valhall_plane(unsigned slot){return (slot+1u)<<26;}
static int valhall_views(MaliQueue *q,uint8_t *mem){
    for(unsigned i=0;i<BOARD_OUTPUTS;i++)if(q->targets&(1u<<i)){
        Display *d=q->views+i;
        unsigned bytes=valhall_span(d);
        for(unsigned j=0;j<bytes;j+=4096)
            if(!mali_vm_data(&q->vm,valhall_plane(i)+j,(uint8_t *)d->pixels+j))return 0;
    }
    // Uniforms supply destination, byte stride and packed colour. Each
    // thread stores one pixel at dst + global_y * stride + global_x * 4.
    static const uint64_t fill[]={
        0x00a0c100000a813dull, // IMUL r1, r61, u0.w1
        0x00a0c40000008001ull, // IADD r4, r1, u0.w0
        0x0110c500000000c0ull, // MOV zero into high address word
        0x01a3c40000273c04ull, // SHADDX r4:r5, r4:r5, r60, 2
        0x0091c60000000082ull, // MOV r6, u1.w0
        0x0061460218000004ull, // STORE.i32.slot0
        0x0800c00000000000ull,0x7800c00000000000ull // WAIT0, END
    };
    // Hinted glyphs use byte coverage. Blend packed RB and G separately
    // as (background * 256 + alpha * (ink - background)) >> 8, matching tint.
    static const uint64_t mask[]={
        0x00a0c100000a873dull,0x00a0c20000008601ull, // row = u3.lo + y*u3.hi
        0x0110c300000000c0ull,0x01a3c20000073c02ull, // row + x
        0x0060868200000002ull,                       // LOAD.i8 r6
        0x00a0c100000a813dull,0x00a0c40000008001ull, // output row
        0x0110c500000000c0ull,0x09a3c40000273c04ull, // + x*4, WAIT0
        0x00a0c700000a8306ull,0x00a0c70000008207ull, // RB = r6*u1.hi + u1.lo
        0x00a0c800000a8506ull,0x00a0c80000008408ull, // G  = r6*u2.hi + u2.lo
        0x0110c900ff00ffc0ull,0x0110ca0000ff00c0ull, // 0xff00ff, 0xff00
        0x00b4c7001009ca07ull,0x00b4c800100aca08ull, // RSHIFT_AND by 8
        0x00a0c60000000807ull,0x0061460218000004ull, // combine, STORE.i32
        0x0800c00000000000ull,0x7800c00000000000ull
    };
    memcpy(mem+256,fill,sizeof fill);
    memcpy(mem+512,mask,sizeof mask);
    // One read-only atlas per desktop session. Never map the app's memory.
    uint8_t *atlas=mem+3*4096;
    memcpy(atlas,q->font,q->font_bytes);
    memset(atlas+q->font_bytes,0,(-q->font_bytes)&4095);
    for(unsigned i=0;i<q->font_bytes;i+=4096)
        if(!mali_vm_page(&q->vm,VA_FONT+i,atlas+i,0,0))return 0;
    return 1;
}
static int valhall_prepare(MaliQueue *q,uint8_t *mem){
    memset(mem,0,3*4096);
    if(!mali_vm_page(&q->vm,CSF_CODE,mem,0,1)||
       !mali_vm_page(&q->vm,VA_SOURCE,mem+4096,0,0)||
       !mali_vm_data(&q->vm,VA_DEST,mem+8192))return 0;
    uint64_t *code=(void *)mem;
    valhall_address(code,2,VA_SOURCE,VA_SRC_PITCH);
    code[5]=0x0060868218000002ull; // LOAD.i32.slot0 r6, [r2:r3]
    valhall_address(code+6,4,VA_DEST,VA_DST_PITCH);
    code[10]|=1ull<<59;            // wait for slot 0 before consuming r6
    code[11]=0x0061460218000004ull; // STORE.i32.slot0 r6, [r4:r5]
    code[12]=0x0800c00000000000ull; // WAIT0
    code[13]=0x7800c00000000000ull; // END
    uint32_t *src=(void *)(mem+4096);
    for(unsigned y=0;y<VA_HEIGHT;y++)
        for(unsigned x=0;x<VA_WIDTH;x++)src[y*VA_SRC_PITCH+x]=valhall_pixel(x,y);
    memset(mem+8192,0xa5,4096);
    q->pixels=(void *)(mem+8192);
    // Keep the complete ring available for wraparound. The immutable
    // descriptors occupy the unused tail of the read-only test image.
    uint64_t *spd=(void *)(mem+(VA_SPD-CSF_CODE)),*tsd=(void *)(mem+(VA_TSD-CSF_CODE));
    spd[0]=(0x3000ull<<32)|0x18; // R60/R61 preload, compute, 64 registers
    spd[1]=CSF_CODE;
    tsd[0]=31ull<<32; // no workgroup memory
    if(q->targets){
        spd[4]=spd[0];spd[5]=CSF_CODE+256;
        uint64_t *masked=(void *)(mem+(VA_MASK-CSF_CODE));
        masked[0]=spd[0];masked[1]=CSF_CODE+512;
        return valhall_views(q,mem);
    }
    return 1;
}
static uint64_t *valhall_begin(uint64_t *p,unsigned program){
    *p++=(34ull<<56)|1; // request compute
    *p++=(23ull<<56)|1; // compute scoreboard 1, load/store scoreboard 0
    *p++=1ull<<56; // empty resource table
    *p++=(1ull<<56)|(8ull<<48); // no uniforms
    *p++=(1ull<<56)|(16ull<<48)|program;
    *p++=(1ull<<56)|(24ull<<48)|VA_TSD;
    return p;
}
static uint64_t *valhall_end(uint64_t *p){
    *p++=34ull<<56; // release compute
    *p++=(36ull<<56)|(32ull<<40)|0x233; // flush caches, latest flush ID = r32 (0)
    *p++=(3ull<<56)|(1<<16);
    return p;
}
static uint64_t *valhall_dispatch(uint64_t *p){
    p=valhall_begin(p,VA_SPD);
    const unsigned grid[]={0,7|(3<<10),0,0,0,VA_WIDTH/8,VA_HEIGHT/4,1};
    for(unsigned i=0;i<8;i++)*p++=(2ull<<56)|((uint64_t)(32+i)<<48)|grid[i];
    *p++=(4ull<<56)|(2<<14)|1; // RUN_COMPUTE, Z increment 1
    *p++=(3ull<<56)|(2<<16);
    return valhall_end(p);
}
// Only inspect pixels after retirement. Include row padding and the tail
// of the DMA page so a pitch error cannot be mistaken for a valid result.
static int valhall_copied(const MaliQueue *q){
    for(unsigned i=0;i<1024;i++){
        unsigned x=i%VA_DST_PITCH,y=i/VA_DST_PITCH;
        uint32_t expected=x<VA_WIDTH&&y<VA_HEIGHT?valhall_pixel(x,y):0xa5a5a5a5u;
        if(q->pixels[i]!=expected)return 0;
    }
    return 1;
}
