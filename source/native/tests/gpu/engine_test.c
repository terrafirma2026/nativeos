// Compare hybrid rendering to the same scene painted entirely in software.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define PANEL_TEST 1
static int due,submits,fault;
#define DISPLAY_DUE() due
#include "../../../display/raster.h"
#include "drivers/gpu/tiles.h"

enum { W=640,H=360,PITCH=656 };
static Canvas memory;
static uint32_t pixels[PITCH*H],reference[PITCH*H],wall[W*H];
static const uint32_t image[]={0xffabcdef,0x80334455,0,0,0xff808080,0xffffffff};
static int render(const Display *d,const SceneList *s,const uint32_t *base,Damage *damage,unsigned n){
    submits++;
    if(fault)return GPU_FAULT;
    if(n!=1||damage->w<W||damage->h<H)return GPU_DECLINED;
    GpuFill fills[FILL_LIMIT];
    unsigned batch;
    int left=tile_plan(s,*damage,!!base,damage,fills,&batch);
    assert(left>=0&&batch);
    for(unsigned i=0;i<batch;i++){
        Damage r=fills[i].rect;
        for(int y=r.y;y<r.y+r.h;y++)
            for(int x=r.x;x<r.x+r.w;x++)d->pixels[y*d->pitch+x]=fills[i].ink;
    }
    return left;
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
int main(void){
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
    puts("PASS GPU/CPU composition, clipped images, alpha, scaling, glyphs, damage and idle");
}
