// Compare every physical pixel and each pitch guard with a full redraw.
// No GOP, display hardware or platform timer required.
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned due,interrupts;
#define PANEL_TEST 1
#define DISPLAY_WAKE() (++interrupts)
#define DISPLAY_DUE() (due)
#include "drivers/gpu/output.h"
#include "../../../display/raster.h"
#include "ui/adapters/displays.h"
static struct {Display mode;} gpu_fb[DISPLAY_MAX];
static unsigned gpu_count;
#include "drivers/gpu/layout.h"

enum {W=323,H=175,PITCH=336,W2=222,H2=158,PITCH2=240};
static uint32_t pages[2][PITCH*H],second[PITCH2*H2],base[W*H],saved[PITCH*H];
static Canvas memory;
static SceneList extra;
static MonitorList detected;
static int ui_arrange(const UiMonitor *p,unsigned count){
    return apply_layout(&connected,p,count);
}
static void ui_detect(void){
    assert(apply_layout(&detected,detected.monitors,detected.count));
}
static void layout_test(void){
    gpu_count=2;
    gpu_fb[0].mode=(Display){pages[0],W,H,PITCH,0};
    gpu_fb[1].mode=(Display){second,W2,H2,PITCH2,0};
    detected=(MonitorList){.count=2,.index={0,1},.monitors={
        {.id=27,.width=W,.height=H,.active=1,.selectable=1,.primary=1},
        {.id=52,.width=W2,.height=H2,.active=1,.selectable=1,.x=W,.y=30}}};
    ui_detect();
    assert(screen.width==W+W2&&screen.height==30+H2&&outputs.count==2);
    outputs.wall_w=W;outputs.wall_h=H;
    // The origin of the short right output is inside the second strip.
    // Its background must use local coordinates and a centred crop.
    SceneList empty={0};
    assert(compose_slice(&memory.strips,base,raster_span,NULL,&empty,&(Damage){0,0,screen.width,screen.height},1,NULL));
    assert(writes==W*H+W2*H2);
    for(unsigned y=0;y<H;y++)for(unsigned x=0;x<PITCH;x++)
        assert(pages[0][y*PITCH+x]==(x<W?base[y*W+x]:0));
    for(unsigned y=0;y<H2;y++)for(unsigned x=0;x<PITCH2;x++){
        if(x>=W2){assert(!second[y*PITCH2+x]);continue;}
        unsigned sx=(W*H2-W2*H+(2*x+1)*H)/(2*H2),sy=(2*y+1)*H/(2*H2);
        assert(second[y*PITCH2+x]==base[sy*W+sx]);
    }
    // Preserve the old scaled background while the new scene paints over it.
    canvas_init((uint32_t *)&memory);
    begin_frame();gpu_fill(W-1,30,2,1,0xfedcba);
    writes=0;
    assert(compose_slice(&memory.strips,base,raster_span,&empty,recording,&(Damage){W-1,30,2,1},1,NULL));
    assert(writes==2&&pages[0][30*PITCH+W-1]==0xfedcba&&second[0]==0xfedcba);
    uint32_t colors[]={11,22,33,44,55},old[5];
    output_span(W-2,30,colors,NULL,5);
    display_finish();
    assert(pages[0][30*PITCH+W-1]==22&&second[0]==33&&second[2]==55);
    memcpy(old,colors,sizeof old);colors[2]=77;writes=0;
    output_span(W-2,30,colors,old,5);
    output_span(W,29,colors,NULL,5);  // gap above right display
    output_span(W-5,H,colors,NULL,5); // gap below left display
    output_span(W+W2,30,colors,NULL,5);
    display_finish();
    assert(writes==1&&second[0]==77);
    int x=W-1,y=30;
    output_move(&x,&y,101,0);assert(x==W+100&&y==30);
    x=W-1;y=0;output_move(&x,&y,101,0);assert(x==W-1&&!y);
    puts("PASS monitor seam, gaps, clipped writes, per-output background and pointer bounds");

    UiMonitor p[DISPLAY_MAX];
    unsigned rev=ui_display_revision();
    assert(ui_monitors(p)==2);
    p[1].x=W-1;assert(!ui_arrange(p,2)); // overlap
    p[1].x=W+1;assert(!ui_arrange(p,2)); // island
    p[1].x=W;p[1].y=H;assert(!ui_arrange(p,2)); // single-point contact
    p[1].y=0;p[1].id++;assert(!ui_arrange(p,2)); // stale connector
    assert(ui_display_revision()==rev&&outputs.heads[1].y==30);
    ui_monitors(p);
    p[0].primary=0;p[0].x=-W;p[0].y=-30;
    p[1].primary=1;p[1].x=p[1].y=0;
    Damage bounds;
    assert(ui_arrange(p,2)&&ui_primary_rect(&bounds));
    assert(bounds.x==W&&bounds.y==30&&bounds.w==W2&&bounds.h==H2);
    assert(screen.pixels==second&&outputs.primary==1);
    p[0].x=0;p[0].y=-H;
    assert(ui_arrange(p,2)&&ui_primary_rect(&bounds));
    assert(!bounds.x&&bounds.y==H&&screen.height==H+H2&&screen.width==W);
    detected.count=1;
    ui_detect();
    assert(outputs.count==1&&screen.width==W&&screen.height==H&&!ui_arrange(p,2));
    detected.count=2;
    ui_detect();
    assert(outputs.count==2&&ui_monitors(p)==2&&p[1].id==52&&outputs.heads[1].fb.pixels==second);
    detected.count=1;
    ui_detect();
    puts("PASS disconnected islands, stale IDs, primary on right and below, reconnect");
}

static void flip_test(void){
    memset(pages,0xa5,sizeof pages);
    assert(canvas_bytes()==sizeof memory);
    canvas_init((uint32_t *)&memory);
    canvas_background(base);
    surface->scratch=&extra;
    for(unsigned frame=0;frame<12;frame++){
        unsigned front=surface->front,back=front^1;
        screen.pixels=pages[back];
        memcpy(saved,pages[front],sizeof saved);
        if(frame==6){
            for(unsigned j=0;j<W*H;j++)base[j]^=0x332211;
            canvas_background(base);
        }
        // Large clipped regions overlap and the isolated right-hand
        // patch disappears on alternating returns to the same back page.
        unsigned offset=frame*3,ink=0x710000+frame;
        begin_frame();
        emit_op(offset,-3,264,144,FILL,0,ink);
        begin_layer();
        emit_op(42,17,258,146,FILL,0,0xabcdef);
        begin_layer();
        if((frame/2)%2==0)emit_op(W-10,41,20,12,FILL,0,0xfe);
        raster_origin=70+frame;
        FrameWork f={0};
        due=1;writes=0;
        assert(present_start(&f,0,raster_span,1)==-1&&!writes&&surface->front==front);
        assert(f.all==(frame%6<2));
        due=0;
        int rc=present_continue(&f,raster_span,1);
        if(!frame){
            assert(rc==-1&&f.cursor.column==STRIP_WIDTH&&!f.cursor.row);
            assert(pages[back][raster_origin*PITCH]==ink&&pages[back][0]==0xa5a5a5a5);
        }
        unsigned yields=0;
        while(rc<0){
            assert(++yields<4096&&surface->front==front&&recording==surface->scratch);
            f.cursor.wake=interrupts;
            rc=present_continue(&f,raster_span,1);
        }
        assert(rc==1&&yields&&surface->front==back&&canvas_visible()==recording);
        assert(!memcmp(saved,pages[front],sizeof saved));
        for(unsigned y=0;y<H;y++)for(unsigned x=0;x<PITCH;x++){
            uint32_t expected=x<W?base[y*W+x]:0xa5a5a5a5;
            if(x>=offset&&x<offset+264&&y<141)expected=ink;
            if(x>=42&&x<300&&y>=17&&y<163)expected=0xabcdef;
            if((frame/2)%2==0&&x>=W-10&&x<W&&y>=41&&y<53)expected=0xfe;
            assert(pages[back][y*PITCH+x]==expected);
        }
    }
    const SceneList *visible=canvas_visible();
    begin_frame();recording->failed=1;
    assert(!present_frame(0,raster_span)&&canvas_visible()==visible);
    puts("PASS 12 interrupted flips, rotated rows, stale page damage and wallpaper invalidation");
}
static void wide_layout_test(void){
    MonitorList list={.count=DISPLAY_MAX};
    gpu_count=list.count;
    connected=(MonitorList){.count=1,.monitors={{.id=8,.primary=1}}};
    for(unsigned i=0;i<list.count;i++){
        unsigned h=i?2160:2400;
        gpu_fb[i].mode=(Display){.width=3840,.pitch=3840,.height=h};
        list.index[i]=i;
        list.monitors[i]=(UiMonitor){.id=i+1,.active=1,.selectable=1,.width=3840,.height=h};
    }
    assert(default_layout(&list)&&outputs.count==8&&outputs.primary==7);
    assert(screen.width==15360&&screen.height==4560);
    assert(list.monitors[3].y==2160&&list.monitors[4].y==2400);
    list.index[2]=1;
    assert(!apply_layout(&list,list.monitors,list.count));
    puts("PASS eight mixed-height outputs, retained primary, wrap and duplicate rejection");
}
int main(void){
    for(unsigned j=0;j<W*H;j++)base[j]=j+1;
    layout_test();
    flip_test();
    wide_layout_test();
}
