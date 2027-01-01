// Compare the actual scanout against a full replay with group skipping disabled.
static unsigned wakes,due;
#define DISPLAY_WAKE() (++wakes)
#define DISPLAY_DUE() due
#include "desktop_fixture.h"
enum { W=1280,H=800,PITCH=W+3 };
static uint32_t pages[2][PITCH*H],reference[PITCH*H];
static SceneList oracle,extra;
static void check(int x,int y){
    assert(panel_valid&&!desk.frame);
    oracle=*canvas_visible();
    DrawOp last=oracle.ops[oracle.used-1];
    assert(last.kind==POINTER&&last.x==x&&last.y==y);
    for(unsigned i=0;i<MAX_OPS/OP_GROUP;i++)oracle.bands[i]=(PixelBounds){0,255,0,255};
    Damage full={0,0,W,H};
    uint32_t *target=screen.pixels;
    screen.pixels=reference;
    assert(compose_slice(&surface->strips,surface->base,raster_span,NULL,&oracle,&full,1,NULL));
    screen.pixels=target;
    assert(!memcmp(target,reference,sizeof reference));
}
static void move(int x,int y){
    panel.mx=x;panel.my=y;
    desktop_mouse(x,y,0,0);
}
static void select_page(void){screen.pixels=pages[surface->front^1];}
int main(void){
    screen=(Display){pages[0],W,H,PITCH,0};
    uint32_t *arena=malloc(canvas_bytes());assert(arena);
    canvas_init(arena);desktop_start();places_start();
    panel.pointer=1;panel.mx=200;panel.my=200;
    desktop_draw();check(200,200);
    const SceneList *first=canvas_visible();
    move(204,200);writes=0;desktop_tick();
    assert(canvas_visible()==first&&writes&&writes<=19*21);
    check(204,200);
    move(W-1,H-1);desktop_tick();check(W-1,H-1);
    move(0,0);desktop_tick();check(0,0);
    live_frames=due=1;move(100,80);writes=0;desktop_tick();
    assert(desk.frame==FRAME_POINTER&&!writes);
    due=0;desktop_progress();
    assert(desk.frame==FRAME_POINTER&&writes);
    move(503,201);
    for(int i=0;i<80&&desk.frame;i++)desktop_progress();
    check(100,80);
    live_frames=0;desktop_tick();check(503,201);
    first=canvas_visible();
    move(550,200);dispatch_input();
    assert(desk.dirty==POINTER_ONLY);
    desktop_draw();assert(first!=canvas_visible());
    check(550,200);
    nav_open(APP_FILES);desktop_draw();
    Bounds r=nav_field(desk.windows[APP_FILES].b);
    first=canvas_visible();
    move(r.x+5,r.y+5);desktop_tick();
    assert(first!=canvas_visible());
    check(panel.mx,panel.my);
    move(10,10);desktop_tick();check(10,10);
    surface->scratch=&extra;panel_valid=0;
    for(int i=0;i<2;i++){select_page();desktop_draw();check(10,10);}
    select_page();move(400,300);desktop_tick();
    assert(pages_match);check(400,300);
    nav_open(APP_NOTEPAD);select_page();desktop_draw();
    select_page();move(401,302);desktop_tick();
    assert(!pages_match);check(401,302);
    select_page();move(402,302);desktop_tick();
    assert(pages_match);check(402,302);
    free(arena);
    puts("PASS pointer clipping, interrupted motion, hover, stale pages and full replay");
}
