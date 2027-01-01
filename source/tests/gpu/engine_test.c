// Compare hybrid rendering to the same scene painted entirely in software.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define PANEL_TEST 1
static int due,submits,fault,copies;
#define DISPLAY_DUE() due
#include "../../display/raster.h"
#include "drivers/gpu/tiles.h"

enum { W=640,H=360,PITCH=656 };
static Canvas memory;
static uint32_t pixels[PITCH*H],reference[PITCH*H],wall[W*H];
static const uint32_t image[]={0xffabcdef,0x80334455,0,0,0xff808080,0xffffffff};
static int render(const Display *d,const SceneList *s,const uint32_t *base,Damage *damage,unsigned n){
    submits++;
    if(fault)return GPU_FAULT;
    if(n!=1||damage->w<W||damage->h<H)return GPU_DECLINED;
    TilePlan plan;
    assert(tile_plan(&plan,s,d,damage,n));
    GpuTile *tiles=plan.tiles;
    for(unsigned i=0;i<plan.count;i++){
        Damage r=tiles[i].rect;
        if(tiles[i].op&&tiles[i].op->kind==IMAGE)copies++;
        unsigned pitch=0;
        const uint32_t *src=tile_pixels(tiles+i,s,base,d->width,&pitch);
        for(int y=0;y<r.h;y++)
            for(int x=0;x<r.w;x++)d->pixels[(r.y+y)*d->pitch+r.x+x]=
                src?src[y*pitch+x]:tiles[i].op?tiles[i].op->ink:0;
    }
    return tile_commit(&plan,damage);
}
static void scene(int x){
    begin_frame();
    gpu_fill(0,0,W-2,H,0x123456);
    begin_layer();
    gpu_blend(x,1,105,21,0x99ee55,128);
    label(30,120,650,30,0xffffff,"Native");
    gpu_blit((Damage){-1,110,6,4},(GpuImage){image,3,3,2},1);
    gpu_blit((Damage){639,200,2,2},(GpuImage){image,3,2,2},0);
}
static void start(uint32_t *p){
    screen=(Display){p,W,H,PITCH,0};
    canvas_init((uint32_t *)&memory);
    canvas_background(wall);
}
static void coverage(void){
    // Exercise both ends of the 64-bit mask and strips crossing window edges.
    begin_frame();
    gpu_fill(0,0,W,H,0x223344);
    begin_layer();
    gpu_fill(-18,5,413,223,0x0000ff);
    gpu_blend(65,14,360,200,0xff0000,55);
    while(recording->nlayers<MAX_LAYERS-1)begin_layer();
    gpu_blend(0,0,W,H,0x00ff00,80);
    begin_layer();
    gpu_fill(11,100,536,223,0x334455);
    label(100,320,1500,30,0xffffff,"Foreground");
    assert(recording->covers==((1ull<<63)|2));
    assert(present_frame(1,raster_span));
    memcpy(reference,pixels,sizeof pixels);
    recording->covers=0;
    Damage all={0,0,W,H};
    assert(compose_slice(&memory.strips,wall,raster_span,NULL,recording,&all,1,NULL));
    assert(!memcmp(reference,pixels,sizeof pixels));
}
static void occlusion(void){
    // Move a whole command group under a solid window, then uncover it.
    for(int step=0;step<3;step++){
        begin_frame();
        for(int j=0;j<OP_GROUP;j++)gpu_fill((step?210:10)+j,50,1,1,0xabcd);
        begin_layer();
        gpu_fill(step==2?300:0,0,300,100,0x4321);
        FrameWork f={0};writes=0;
        assert(present_start(&f,!step,raster_span,0)==1);
        if(step==1)assert(!f.count&&!writes);
        assert(pixels[50*PITCH+210]==(step==2?0xabcd:0x4321));
    }
    assert(pixels[50*PITCH+10]==wall[50*W+10]);
}
static void images(void){
    enum { IW=259,IH=130,IP=271 };
    static uint32_t src[IP*IH];
    for(unsigned i=0;i<IP*IH;i++)src[i]=0x1234ff^(i*355);
    GpuImage im={src,IP,IW,IH};
    gpu_bind((GpuBackend){.render=render});
    begin_frame();
    gpu_blit((Damage){-3,-2,IW,IH},im,0);
    gpu_blit((Damage){256,0,128,128},im,0);
    gpu_blit((Damage){384,0,IW,IH},im,1);
    assert(present_frame(1,raster_span)&&copies==1);
    for(int y=0;y<128;y++)for(int x=0;x<256;x++)
        assert(pixels[y*PITCH+x]==src[(y+2)*IP+x+3]);
    assert(pixels[256+74]==src[74*IW/128]&&pixels[384]==wall[384]);
    graphics_shutdown();
}
static void plan_regions(void){
    screen=(Display){NULL,3840,2160,3840,0};
    canvas_init((uint32_t *)&memory);
    begin_frame();
    gpu_fill(0,0,3840,2160,0x123456);
    TilePlan p;
    Damage full={0,0,3840,2160};
    assert(tile_plan(&p,recording,&screen,&full,1)&&p.count==1&&!p.left);
    begin_layer();
    gpu_blend(110,25,630,182,344,200);
    assert(tile_plan(&p,recording,&screen,&full,1)&&p.count==2&&p.left==4);
    assert(p.tiles[0].rect.x==768&&p.tiles[0].rect.h==256);
    assert(!p.tiles[1].rect.x&&p.tiles[1].rect.y==256);
    Damage changes[]={{-8,512,264,100},{1024,0,480,64},{47,55,20,24}};
    assert(tile_plan(&p,recording,&screen,changes,3)&&p.count==2&&p.left==1);
    assert(p.tiles[0].rect.w==256&&p.cpu[0].x==47&&changes[0].x==-8);
    assert(tile_commit(&p,changes)==1&&changes[0].x==47);
    puts("PASS 4K solid and mixed rows, multi-region clipping and deferred CPU damage");
}
int main(void){
    plan_regions();
    for(unsigned i=0;i<W*H;i++)wall[i]=i;
    start(reference);
    scene(3);assert(present_frame(0,raster_span));
    assert(reference[PITCH*110]==0xabcdef&&reference[PITCH*110+4]==0x123456);
    assert(reference[PITCH*200+639]==image[0]);
    assert(reference[PITCH*110+1]==tint(0x123456,image[1],129));
    assert(reference[PITCH+3]==tint(0x123456,0x99ee55,128));
    gpu_bind((GpuBackend){.render=render});
    start(pixels);
    scene(3);
    FrameWork f={0};
    due=1;
    assert(present_start(&f,0,raster_span,1)<0&&!submits);
    due=0;
    assert(present_continue(&f,raster_span,1)==1&&submits==1);
    assert(!memcmp(reference,pixels,sizeof pixels));
    scene(3);assert(present_frame(0,raster_span)&&submits==1);
    scene(6);assert(present_frame(0,raster_span)&&submits==2);
    begin_frame();
    gpu_blit((Damage){0,0,2,1},(GpuImage){image,1,2,1},1);
    assert(!present_frame(0,raster_span)&&submits==2);
    // A fully consumed frame must perform zero CPU writes. A fault
    // invalidates the scene without touching any of the submitted pixels.
    begin_frame();gpu_fill(0,0,W,H,0x223344);
    writes=0;
    assert(present_frame(1,raster_span)&&!writes);
    for(int y=0;y<H;y++)for(int x=0;x<PITCH;x++)
        assert(pixels[y*PITCH+x]==(x<W?0x223344:0));
    fault=1;scene(6);
    assert(!present_frame(1,raster_span)&&!surface->valid&&!writes);
    graphics_shutdown();
    scene(6);assert(present_frame(0,raster_span));
    start(reference);
    scene(6);assert(present_frame(0,raster_span));
    assert(!memcmp(reference,pixels,sizeof pixels));
    fault=0;start(pixels);
    coverage();occlusion();images();
    puts("PASS opaque layer skipping, partial overlap, cropped image copies and mixed tiles");
    puts("PASS GPU/CPU composition, clipped images, alpha, scaling, glyphs, damage and idle");
}
