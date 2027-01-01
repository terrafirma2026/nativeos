// Decode the submitted command stream on a simulated RK3588 bus. Compare
// the entire scanout, including untouched pitch padding, to CPU composition.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define PANEL_TEST 1
static int due;
#define DISPLAY_DUE() due
#include "display/raster.h"
#include "boards/orange-pi-5-plus/board.h"
#include "boot/arm64/tree.h"
#include "core/dma.h"
#ifdef RGA_TEST_4K
enum { W=3840,H=2160 };
#else
enum { W=640,H=360 };
#endif
enum { PITCH=W+16,IW=259,IH=130,IP=271 };
static _Alignas(4096) uint32_t pixels[PITCH*H],image[IP*IH];
static uint32_t reference[PITCH*H],wall[W*H],cached[IP*IH];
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
#include "drivers/gpu/rk3588_rga.h"
static int desktop_job,*executing=&desktop_job;
static int io_busy(void *owner){return 0;}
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
        assert(w>=2&&w<=W&&h>=2&&h<=H&&q[18]==PITCH);
        assert(dst>=pixels&&dst+(h-1)*PITCH+w<=pixels+PITCH*H);
        assert((dst-pixels)%PITCH+w<=W&&!q[27]&&!q[28]&&!q[29]&&!q[30]&&!q[31]);
        assert(!q[1]&&!q[14]&&!q[20]);
        if(!q[0]){
            assert(src>=image&&src+(h-1)*IP+w<=image+IP*IH&&q[6]==IP&&q[7]==q[19]);
            copies++;
        }else{assert(q[0]==2&&!src);fills++;}
        for(unsigned y=0;y<h;y++)
            for(unsigned x=0;x<w;x++)dst[y*PITCH+x]=src?src[y*IP+x]:q[11];
    }
}
static int io_await(int (*fn)(void *,Engine *),void *ctx,void *owner){
    Engine e={10,INT64_MAX};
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
    execute(count);
    regs[3]=((count-1)<<20)|((count-(fail==2))<<8);
    regs[4]|=4|(fail==3?2:0);
    regs[7]=fail==4?2:0;
    assert(rga_irq(148)&&!regs[4]);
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
    rga_discover(dt,&screen);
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
    canvas_init((uint32_t *)&memory);
    canvas_background(wall);
    memset(p,0xc5,sizeof pixels);
    scene();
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
    pmu[0x290/4]=1<<18;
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
        assert(graphics.render(&screen,recording,wall,d,2)==GPU_DECLINED&&!starts);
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
    rga_discover(changed,&screen);
    rga_start();
    assert(arm_count==1&&!rga.base&&!reads&&!graphics.render);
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
