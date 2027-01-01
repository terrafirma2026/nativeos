// Valhall v10. A linear 32-bit copy uses one invocation per pixel.
// The code page is read-only and executable. Neither image is executable.
enum { VA_SOURCE=CSF_CODE+4096, VA_DEST=VA_SOURCE+4096,
       VA_SPD=CSF_RING+512, VA_TSD=CSF_RING+576,
       VA_WIDTH=32, VA_HEIGHT=16, VA_SRC_PITCH=40, VA_DST_PITCH=48 };
_Static_assert(VA_SRC_PITCH>=VA_WIDTH&&VA_DST_PITCH>=VA_WIDTH&&
               VA_HEIGHT*VA_SRC_PITCH<=1024&&VA_HEIGHT*VA_DST_PITCH<=1024&&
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
    // Read-only descriptors beyond the command range in the ring page.
    uint64_t *spd=q->ring+(VA_SPD-CSF_RING)/8,*tsd=q->ring+(VA_TSD-CSF_RING)/8;
    spd[0]=(0x3000ull<<32)|0x18; // R60/R61 preload, compute, 64 registers
    spd[1]=CSF_CODE;
    tsd[0]=31ull<<32; // no workgroup memory
    return 1;
}
static uint64_t *valhall_dispatch(uint64_t *p){
    *p++=(34ull<<56)|1; // request compute
    *p++=(23ull<<56)|1; // compute scoreboard 1, load/store scoreboard 0
    *p++=1ull<<56; // empty resource table
    *p++=(1ull<<56)|(8ull<<48); // no uniforms
    *p++=(1ull<<56)|(16ull<<48)|VA_SPD;
    *p++=(1ull<<56)|(24ull<<48)|VA_TSD;
    const unsigned grid[]={0,7|(3<<10),0,0,0,VA_WIDTH/8,VA_HEIGHT/4,1};
    for(unsigned i=0;i<8;i++)*p++=(2ull<<56)|((uint64_t)(32+i)<<48)|grid[i];
    *p++=(4ull<<56)|(2<<14)|1; // RUN_COMPUTE, Z increment 1
    *p++=(3ull<<56)|(2<<16);
    *p++=34ull<<56; // release compute
    *p++=(36ull<<56)|(32ull<<40)|0x233; // flush caches, latest flush ID = r32 (0)
    *p++=(3ull<<56)|(1<<16);
    return p;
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
