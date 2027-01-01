// Decode the submitted command stream on a simulated RK3588 bus. Compare
// the entire scanout, including untouched pitch padding, to CPU composition.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define PANEL_TEST 1
static int due;
#define DISPLAY_DUE() due
#include "drivers/gpu/output.h"
#include "display/raster.h"
#include "ui/adapters/displays.h"
static struct {Display mode;} gpu_fb[2];
static unsigned gpu_count;
#include "drivers/gpu/layout.h"
#include "boards/orange-pi-5-plus/board.h"
#include "boot/arm64/tree.h"
#include "core/dma.h"
typedef uint64_t UINT64;
typedef int (*IoStep)(void *,Engine *);
static struct {void *owner;} *pending_io;
#include "core/work.h"
#ifdef RGA_TEST_4K
enum { W=3840,H=2160 };
#else
enum { W=640,H=360 };
#endif
enum { PITCH=W+16,IW=259,IH=130,IP=271 };
static _Alignas(4096) uint32_t pixels[PITCH*H],image[IP*IH];
static uint32_t reference[PITCH*H],wall[W*H],cached[IP*IH];
enum { W2=800,H2=480,P2=832 };
static _Alignas(4096) uint32_t other[P2*H2],expected[P2*H2];
static unsigned block_second;
static Canvas memory;
static uint32_t cru[1024],pmu[256],regs[96];
static unsigned arm_count,reads,starts,fills,copies,fail,irq_enabled,denied;
static struct {const char *driver;} arm_device[ARM_DEVICES];
static void device(const char *name,uintptr_t base,unsigned cls,unsigned irq,const char *driver){
    assert(base==0xfdb80000&&irq==148&&cls==0x038000);
    arm_device[arm_count++].driver=driver;
}
static int gic_route(unsigned irq,int enable){
    assert(irq==148);
    if(denied&&enable)return 0;
    irq_enabled=enable;
    return 1;
}
static int arm_dma_window(const void *p,uint64_t n){
    uintptr_t offset=(uintptr_t)p-(uintptr_t)image;
    if(offset<sizeof image)return n<=sizeof image-offset;
    offset=(uintptr_t)p-(uintptr_t)other;
    if(offset<sizeof other)return !block_second&&n<=sizeof other-offset;
    offset=(uintptr_t)p-(uintptr_t)pixels;
    return offset<sizeof pixels&&n<=sizeof pixels-offset;
}
static int cache_dma(const void *p,uint64_t bytes,int strict){
    return arm_dma_window(p,bytes);
}
#include "core/memory/dma_region.h"
static uint32_t *reg_ptr(uintptr_t p){
    assert(!(p&3));
    if(p-0xfd7c0000<sizeof cru)return cru+(p-0xfd7c0000)/4;
    if(p-0xfd8d8000<sizeof pmu)return pmu+(p-0xfd8d8000)/4;
    assert(p-0xfdb80000<sizeof regs&&!(cru[0x8b4/4]&0x380));
    return regs+(p-0xfdb80000)/4;
}
static unsigned read32(uintptr_t p){
    if(p-0xfdb80000<sizeof regs)reads++;
    return *reg_ptr(p);
}
static void write32(uintptr_t p,uint32_t v){
    uint32_t *r=reg_ptr(p);
    if(p==0xfd7c08b4){
        assert(!(v&~0x03800380u));
        *r=(*r&~(v>>16))|(v&65535);
    }else if(p==0xfdb80010){
        assert((v&0xf0)==0xf0);
        *r=v&0x4846f00;
    }else if(p==0xfdb80000&&v==0x58){
        assert(!regs[4]&&!regs[64]);
        regs[0]=fail==7?0x58:0;
        regs[3]=fail==5&&starts?1:0;
    }else if(p==0xfdb80004){
        assert(irq_enabled&&regs[0]==6&&(regs[4]&0x700)==0x700&&(v&7)==1);
        *r=v;
        regs[3]=1;
        starts++;
    }else *r=v;
}
#include "drivers/board/rk3588.h"
#include "drivers/gpu/rk3588_planes.h"
#include "drivers/gpu/rk3588_rga.h"
static int desktop_job,*executing=&desktop_job;
static uint64_t ticks(void){return 10;}
static uint64_t ticks_ms(unsigned n){return n;}
static uint64_t ticks_us(unsigned n){return n;}
static void io_delay(uint64_t ticks){
    if(fail==7&&ticks==10){regs[0]=0;return;}
    assert(ticks==1);
}
static void arm_log(const char *line){}
static void *dma_pages(uint32_t key,unsigned n);
static int io_await(int (*fn)(void *,Engine *),void *ctx,void *owner);
int mali_frames;
unsigned mali_targets;
static unsigned frame_count,letters;
int board_mali_active(void){return mali_frames>0;}
const char *board_mali_stop(void){mali_frames=0;return "off";}
int board_mali_submit(const MaliDraw *f,unsigned count){
    assert(mali_frames==1&&count>0&&count<=MALI_DRAWS);
    for(unsigned i=0;i<count;i++,f++){
        assert(f->slot<gpu_count&&(mali_targets&(1u<<f->slot)));
        Display d=gpu_fb[f->slot].mode;
        assert(f->x+f->w<=d.width&&f->y+f->h<=d.height);
        if(f->stride){
            assert(f->offset+(f->h-1)*f->stride+f->w<=sizeof hinted_ink);
            letters++;
        }
        for(unsigned y=0;y<f->h;y++)for(unsigned x=0;x<f->w;x++)
            d.pixels[(f->y+y)*d.pitch+f->x+x]=f->stride?
                tint(f->bg,f->ink,hinted_ink[f->offset+y*f->stride+x]):f->ink;
    }
    frame_count++;
    mali_frames=2;
    return 1;
}
#include "drivers/gpu/rga2.h"
static _Alignas(4096) RgaCommand list[TILE_LIMIT];
static void *dma_pages(uint32_t key,unsigned n){
    assert(key==rga.slot&&n==3);
    return fail==6?NULL:list;
}
static void execute(unsigned n){
    assert(regs[2]==(uintptr_t)list&&n<=TILE_LIMIT);
    for(unsigned k=0;k<n;k++){
        uint32_t *q=list[k].word;
        unsigned w=1+(q[19]&65535),h=1+(q[19]>>16);
        uint32_t *dst=(uint32_t *)(uintptr_t)q[15],*src=(uint32_t *)(uintptr_t)q[2];
        unsigned second=(uintptr_t)dst-(uintptr_t)other<sizeof other;
        unsigned pitch=second?P2:PITCH,width=second?W2:W,height=second?H2:H;
        uintptr_t offset=(uintptr_t)dst-(uintptr_t)(second?other:pixels);
        assert(w>=2&&w<=width&&h>=2&&h<=height&&q[18]==pitch);
        assert(!(offset&3)&&offset<4*height*pitch&&offset/4+(h-1)*pitch+w<=pitch*height);
        assert((offset/4)%pitch+w<=width&&!q[27]&&!q[28]&&!q[29]&&!q[30]&&!q[31]);
        assert(!q[1]&&!q[14]&&!q[20]);
        if(!q[0]){
            assert(src>=image&&src+(h-1)*IP+w<=image+IP*IH&&q[6]==IP&&q[7]==q[19]);
            copies++;
        }else{assert(q[0]==2&&!src);fills++;}
        for(unsigned y=0;y<h;y++)
            for(unsigned x=0;x<w;x++)dst[y*pitch+x]=src?src[y*IP+x]:q[11];
    }
}
static int io_await(int (*fn)(void *,Engine *),void *ctx,void *owner){
    Engine e={10,INT64_MAX};
    if(owner==&mali_frames){
        if(fn==mali_stopped)return fn(ctx,&e);
        assert(fn(ctx,&e)==IO_PENDING);
        mali_frames=1;
        return fn(ctx,&e);
    }
    assert(ctx==owner&&channel_live(ctx)&&!rga_irq(147));
    assert(fn(ctx,&e)==IO_PENDING&&e.delay==100);
    unsigned count=1+((regs[1]>>3)&1023);
    assert(rga.count==count);
    regs[4]|=8; // intermediate command cannot retire a list
    assert(rga_irq(148)&&fn(ctx,&e)==IO_PENDING);
    if(fail==1||fail==5){
        e.now=110;
        return fn(ctx,&e);
    }
    execute(fail==8?1:count); // Inject a failure after writing only one head.
    regs[3]=((count-1)<<20)|((count-(fail==2))<<8);
    regs[4]|=4|(fail==3||fail==8?2:0);
    regs[7]=fail==4?2:0;
    assert(rga_irq(148)&&!regs[4]&&(io_notices&(1u<<WAKE_GPU)));
    io_notices=0;
    return fn(ctx,&e);
}
static void attach(const void *dt){
    memset(&rga,0,sizeof rga);
    memset(&raster2d,0,sizeof raster2d);
    memset(regs,0,sizeof regs);
    cru[0x8b4/4]=0x3a0;
    regs[10]=0x03263318;
    arm_count=reads=starts=fills=copies=0;
    gpu_bind((GpuBackend){0});
    rk_planes(dt,&gpu_fb[0].mode,&gpu_fb[1].mode);
    rga_discover(dt);
    assert(arm_count==1&&rga.irq==148&&rga.base==0xfdb80000&&!reads);
}
static void scene(void){
    begin_frame();
    gpu_fill(0,0,W,320,0x18395f);
    begin_layer();
    gpu_blit((Damage){-3,-2,IW,IH},(GpuImage){image,IP,IW,IH},0);
    gpu_blit((Damage){256,0,256,128},(GpuImage){cached,IP,256,128},0);
    gpu_blit((Damage){0,128,128,128},(GpuImage){image,IP,IW,IH},0);
    gpu_blit((Damage){128,128,IW,IH},(GpuImage){image,IP,IW,IH},1);
    gpu_blend(312,242,290,24,0xa08060,110);
    label(55,490,630,40,0x44ff55,"NativeOS");
}
static void paint(uint32_t *p){
    screen=(Display){p,W,H,PITCH,0};
    gpu_count=outputs.count=1;
    gpu_fb[0].mode=screen;
    gpu_fb[1].mode=(Display){0};
    outputs.heads[0]=(GpuHead){.fb=screen};
    outputs.wall_w=outputs.wall_h=0;
    canvas_init((uint32_t *)&memory);
    canvas_background(wall);
    memset(p,0xc5,sizeof pixels);
    scene();
}
static void pair(int cpu,int stacked){
    paint(cpu?reference:pixels);
    uint32_t *right=cpu?expected:other;
    memset(right,0xc5,sizeof other);
    gpu_fb[1].mode=(Display){right,W2,H2,P2,0};
    gpu_count=2;
    outputs.wall_w=W;outputs.wall_h=H;
    MonitorList l={.count=2,.index={1,0},.monitors={
        {.id=2,.width=W2,.height=H2,.active=1,.selectable=1,.primary=1},
        {.id=1,.width=W,.height=H,.active=1,.selectable=1,
         .x=stacked?-16:-W,.y=stacked?-H:-16}}};
    assert(apply_layout(&l,l.monitors,2));
}
static void pair_scene(int stacked,int update){
    begin_frame();
    gpu_fill(0,0,screen.width,screen.height,0x164273);
    begin_layer();
    gpu_blend(78,211,470,17,0xff8833,80);
    if(!update)return;
    begin_layer();
    gpu_blit((Damage){stacked?29:W-131,stacked?H-67:29,IW,IH},(GpuImage){image,IP,IW,IH},0);
    begin_layer();
    gpu_fill(32,48,224,112,0x456789);
}
static void text_scene(unsigned mode){
    begin_frame();
    gpu_fill(0,0,W,H,mode==2?0xef902817:0x902817);
    if(!mode)gpu_blend(0,0,W,H,0x10cd78,120);
    begin_layer();
    for(unsigned i=0;i<4;i++){
        unsigned em=11+i,id='W'-32;
        const Glyph *g=glyph_face(id,em);
        int x=mode==1?16:(int)i*32-2;
        emit_op(x,60,g->w,g->h,LETTER,(em<<7)|id,0x7431eeu+i);
    }
}
static void text_test(const void *dt){
    for(unsigned mode=0;mode<3;mode++){
        paint(reference);text_scene(mode);assert(present_frame(1,raster_span));
        paint(pixels);attach(dt);rga_start();
        letters=0;mali_frames=mali_targets=1;
        text_scene(mode);
        assert(present_frame(1,raster_span)&&letters==(mode?0:8)); // row boundary
        assert(!memcmp(pixels,reference,sizeof pixels));
        Damage r={0,60,120,12};
        assert(graphics.render(&screen,recording,wall,&r,1)==(mode?GPU_DECLINED:0));
        assert(letters==(mode?0:12));
        if(!mode){
            MaliDraw draws[4];
            unsigned budget=4096;
            assert(!mali_layers(recording,r,outputs.heads,0,draws,4,&budget)); // needs five
            budget=2;
            assert(!mali_layers(recording,r,outputs.heads,0,draws,4,&budget)&&!budget);
            recording->ops[recording->used-1].arg=15<<7;
            assert(graphics.render(&screen,recording,wall,&r,1)==GPU_DECLINED);
        }
        graphics_shutdown();
    }
    puts("PASS hinted text, clipped margins, translucent base, overlap, atlas and budget limits");
}
// A clipped title bar, border, translucent selection and contrasted label.
// The second wash folds into the first. A label across a seam must decline.
static void panel_scene(unsigned alpha,int seam){
    begin_frame();
    gpu_fill(0,0,W,H,0x203040);
    begin_layer();
    gpu_fill(4,0,112,60,0x708090);
    gpu_fill(5,1,110,58,0x31405b);
    gpu_blend(14,8,80,30,0x0780ef,alpha);
    gpu_blend(14,8,80,30,0xb03ca8,256-alpha);
    const Glyph *g=glyph_face(33,13);
    emit_op(seam?11:18,12,g->w,g->h,LETTER,(13<<7)|33,0xf8f0ee);
}
static void panels(const void *dt){
    paint(pixels);attach(dt);rga_start();
    mali_frames=mali_targets=1;
    Damage area={0,0,128,64};
    for(unsigned alpha=1;alpha<256;alpha++){
        panel_scene(alpha,0);
        MaliDraw draws[5];
        unsigned budget=64;
        assert(mali_layers(recording,area,outputs.heads,0,draws,5,&budget)==5);
        assert(draws[4].stride&&draws[4].bg==tint(tint(0x31405b,0x0780ef,alpha),0xb03ca8,256-alpha));
        budget=64;assert(!mali_layers(recording,area,outputs.heads,0,draws,4,&budget));
        budget=7;assert(!mali_layers(recording,area,outputs.heads,0,draws,5,&budget));
        unsigned before=frame_count;
        assert(!graphics.render(&screen,recording,wall,&area,1)&&frame_count==before+1);
        for(int y=0;y<64;y++){
            uint32_t row[128]={0};
            assert(raster_span(recording,0,y,128,row,wall+y*W)==row);
            assert(!memcmp(row,pixels+y*PITCH,sizeof row));
            assert(pixels[y*PITCH+128]==0xc5c5c5c5);
        }
    }
    panel_scene(128,1);
    unsigned before=frame_count;
    assert(graphics.render(&screen,recording,wall,&area,1)==GPU_DECLINED&&frame_count==before);
    graphics_shutdown();
    puts("PASS Mali ordered window layers, all 255 opacity values, glyph seam and partial batch rejection");
}
static void panel_seam(int stacked){
    int x=stacked?64:W-64,y=stacked?H-32:64;
    Damage a={x,y,128,64};
    begin_frame();
    gpu_fill(x,y,128,64,0x281035);
    gpu_fill(x+4,y+4,120,56,0x223080);
    gpu_blend(x+12,y+12,104,40,0x972deb,130);
    const Glyph *g=glyph_face(55,14);
    emit_op(x+64-g->w/2,y+32-g->h/2,g->w,g->h,LETTER,(14<<7)|55,0xe4fbee);
    unsigned before=frame_count,seen=letters;
    for(mali_targets=1;mali_targets<3;mali_targets++)
        assert(graphics.render(&screen,recording,wall,&a,1)==GPU_DECLINED&&frame_count==before);
    assert(!graphics.render(&screen,recording,wall,&a,1)&&frame_count==before+1&&letters==seen+2);
    for(int j=0;j<64;j++){
        uint32_t row[128]={0};
        assert(raster_span(recording,x,y+j,128,row,row)==row);
        for(unsigned i=0;i<outputs.count;i++){
            const GpuHead *head=outputs.heads+i;
            Damage clip=tile_intersect((Damage){x,y+j,128,1},head->x,head->y,&head->fb);
            if(!clip.w)continue;
            const uint32_t *dst=head->fb.pixels+(clip.y-head->y)*head->fb.pitch+clip.x-head->x;
            assert(!memcmp(row+(clip.x-x),dst,4*clip.w));
        }
    }
}
static void pair_text(int stacked){
    pair_scene(stacked,1);
    const Glyph *g=glyph_face(33,12);
    begin_layer();
    int x=stacked?400:W+400,y=stacked?H+120:120;
    gpu_fill(x,y,112,32,0x214065);
    emit_op(x+8,y+6,g->w,g->h,LETTER,(12<<7)|33,0xed723a);
}
static void dual(const void *dt){
    for(int stacked=0;stacked<2;stacked++){
        pair(1,stacked);
        pair_scene(stacked,1);
        assert(present_frame(1,raster_span));
        for(int mode=0;mode<3;mode++){
            fail=0;
            pair(0,stacked);
            attach(dt);
            block_second=mode==1;
            rga_start();
            assert(raster2d.targets==(block_second?1:3));
            assert(!rga_copyable(pixels,PITCH,(Damage){0,0,128,32}));
            assert(!rga_copyable(other,P2,(Damage){0,0,128,32}));
            pair_scene(stacked,0);
            assert(present_frame(1,raster_span)&&starts==1);
            unsigned previous=fills;
            pair_scene(stacked,1);
            writes=0;
            fail=mode==2?8:0;
            assert(present_frame(0,raster_span)&&starts==2&&fills==previous+(mode!=2));
            assert(copies==(mode?1:2));
            if(!mode)assert(!writes);
            if(mode==2)assert(!graphics.render&&!irq_enabled);
            assert(!memcmp(pixels,reference,sizeof pixels)&&!memcmp(other,expected,sizeof other));
            graphics_shutdown();
            block_second=0;
        }
    }
    fail=0;
    pair(0,0);
    attach(dt);
    gpu_count=1;rga_start();
    RgaCommand *list=raster2d.list;
    assert(list&&raster2d.targets==1);
    gpu_count=2;rga_start();
    assert(list==raster2d.list&&raster2d.targets==3);
    // No submitted DMA on a disconnected output or an overflowing plan.
    outputs.count=0;
    begin_frame();gpu_fill(0,0,W,H,0x123);
    Damage many[TILE_LIMIT+1];
    for(unsigned i=0;i<=TILE_LIMIT;i++)many[i]=(Damage){0,0,200,100};
    assert(graphics.render(&screen,recording,NULL,many,1)==GPU_DECLINED);
    outputs.count=2;
    assert(graphics.render(&screen,recording,NULL,many,TILE_LIMIT+1)==GPU_DECLINED&&!starts);
    for(unsigned i=0;i<=TILE_LIMIT;i++)assert(many[i].w==200&&many[i].h==100);
    // One-command full-screen fills on both independent destinations.
    begin_frame();
    gpu_fill(0,0,screen.width,screen.height,0x7812);
    writes=0;
    assert(present_frame(1,raster_span)&&starts==1&&fills==2&&!writes);
    // A cropped per-screen wallpaper must never be indexed as a linear desktop.
    begin_frame();
    assert(present_frame(1,raster_span)&&starts==1);
    // Switch to the second output alone without reopening the accelerator.
    outputs.count=1;outputs.primary=0;
    screen=outputs.heads[0].fb;
    outputs.heads[0].x=outputs.heads[0].y=0;
    begin_frame();gpu_fill(0,0,W2,H2,0x591234);
    assert(present_frame(1,raster_span)&&starts==2&&fills==3);
    assert(other[0]==0x591234&&other[(H2-1)*P2+W2-1]==0x591234);
    graphics_shutdown();
    puts("PASS RGA dual horizontal/vertical seams, mixed CPU eligibility, failure, split damage and detach");
}
static void test(const void *dt){
    rk_resources(dt);
    paint(reference);
    assert(present_frame(1,raster_span));
    paint(pixels);
    fail=0;
    attach(dt);
    pmu[0x290/4]=0;
    rga_start();assert(!graphics.render&&!reads);
    pmu[0x290/4]=1<<18; // VO1 alone cannot power RGA2E.
    rga_start();assert(!graphics.render&&!reads);
    pmu[0x290/4]=1<<9;
    uint32_t *blocked[]={pmu+0x120/4,cru+0x8b0/4,cru+0xab4/4};
    unsigned masks[]={256,4,128};
    for(unsigned i=0;i<3;i++){
        *blocked[i]=masks[i];rga_start();assert(!graphics.render&&!reads);
        *blocked[i]=0;
    }
    regs[4]=1<<13;rga_start();assert(!graphics.render);regs[4]=0;
    regs[10]=0;rga_start();assert(!graphics.render&&cru[0x8b4/4]==0x3a0);
    regs[10]=0x03263318;
    regs[3]=1;rga_start();assert(!graphics.render);regs[3]=0;
    denied=1;rga_start();assert(!graphics.render&&!irq_enabled);denied=0;
    fail=6;rga_start();assert(!graphics.render&&!irq_enabled&&cru[0x8b4/4]==0x3a0);
    fail=7;
    attach(dt);rga_start();regs[3]=1;
    Damage rect[MAX_LAYERS*2]={{0,0,W,H}};
    assert(graphics.render(&screen,recording,wall,rect,1)==GPU_DECLINED&&regs[3]==1&&!starts);
    regs[3]=0;
    assert(present_frame(1,raster_span)&&starts==1&&!memcmp(pixels,reference,sizeof pixels));
    graphics_shutdown();
    for(fail=0;fail<=5;fail++){
        paint(pixels);
        attach(dt);
        rga_start();
        assert(graphics.render&&irq_enabled&&arm_device[rga.slot].driver);
        Damage d[MAX_LAYERS*2]={{-2,-2,W+2,H+2},{0,0,20,20}};
        outputs.heads[0].fb.pitch++;
        assert(graphics.render(&screen,recording,wall,d,2)==GPU_DECLINED&&!starts&&d[0].x==-2&&d[1].w==20);
        outputs.heads[0].fb.pitch--;
        due=1;
        assert(graphics.render(&screen,recording,wall,d,1)==GPU_DECLINED&&d[0].x==-2&&!starts);
        due=0;
        assert(present_frame(1,raster_span)==(fail!=5)&&starts==1);
        assert(!rga.result&&!channel_live(&raster2d.channel));
        if(fail==5){
            assert(!surface->valid&&raster2d.failed&&channel_draining(&raster2d.channel));
            assert(!present_frame(1,raster_span)&&starts==1);
        }else assert(!memcmp(pixels,reference,sizeof pixels));
        if(!fail){
            assert(fills&&copies&&graphics.render);
            scene();assert(present_frame(0,raster_span)&&starts==1);
            begin_frame();gpu_fill(0,0,W,H,0x443322);writes=0;
            unsigned old=fills;
            assert(present_frame(1,raster_span)&&starts==2&&!writes&&fills==old+1);
            regs[4]=4;
            assert(rga_irq(148)&&!rga.result); // late duplicate
            for(unsigned y=0;y<H;y++)for(unsigned x=0;x<PITCH;x++)
                assert(pixels[y*PITCH+x]==(x<W?0x443322:0xc5c5c5c5));
        }else if(fail!=5){
            assert(!graphics.render&&!irq_enabled);
            assert(!rga_irq(148)&&channel_draining(&raster2d.channel));
        }
        graphics_shutdown();
    }
    static _Alignas(8) uint8_t changed[384*1024];
    assert(!fdt_open_into(dt,changed,sizeof changed));
    int node=fdt_node_offset_by_compatible(changed,-1,"rockchip,rk3588-rga");
    assert(node>=0&&!fdt_setprop_u32(changed,node,"iommus",123));
    memset(&rga,0,sizeof rga);
    arm_count=reads=0;
    rk_planes(changed,&screen,&(Display){0});
    rga_discover(changed);
    rga_start();
    assert(arm_count==1&&!rga.base&&!reads&&!graphics.render);
    dual(dt);
    fail=0;text_test(dt);panels(dt);
    for(int stacked=0;stacked<2;stacked++){
        pair(1,stacked);pair_text(stacked);
        assert(present_frame(1,raster_span));
        pair(0,stacked);attach(dt);rga_start();
        Display views[2];
        assert(arm_mali_views(views,0)==3);
        block_second=1;assert(arm_mali_views(views,0)==1);
        rk_boot_plane[1]=gpu_fb[1].mode;
        assert(arm_mali_views(views,0)==3&&rk_plane(views+1)==2);
        rk_boot_plane[1].pitch++;
        assert(arm_mali_views(views,0)==1);
        block_second=0;
        frame_count=0;mali_frames=1;mali_targets=3;
        pair_scene(stacked,0);assert(present_frame(1,raster_span)&&frame_count==1);
        letters=0;pair_text(stacked);assert(present_frame(0,raster_span)&&copies&&letters);
        assert(!memcmp(pixels,reference,sizeof pixels)&&!memcmp(other,expected,sizeof other));
        panel_seam(stacked);
        graphics_shutdown();assert(!mali_frames&&!irq_enabled);
    }
    puts("PASS shared Mali layers, split glyphs and RGA copies match CPU across both monitor arrangements");
    printf("PASS RK3588 RGA2E %dx%d CPU match, DMA, pitch, IRQs, reset fencing and unsupported IOMMU\n",W,H);
}
int main(int argc,char **argv){
    static _Alignas(8) uint8_t blob[256*1024];
    for(unsigned i=0;i<W*H;i++)wall[i]=0xf12345^i;
    for(unsigned i=0;i<IP*IH;i++)image[i]=cached[i]=0x8722a054u^(i*355);
    assert(argc>=2);
    for(int i=1;i<argc;i++){
        FILE *file=fopen(argv[i],"rb");assert(file);
        size_t n=fread(blob,1,sizeof blob,file);fclose(file);
        assert(n>40&&n==fdt_totalsize(blob));
        test(blob);
    }
}
