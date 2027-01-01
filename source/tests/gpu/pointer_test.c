// Real layout and pointer routing. Only the monitor inventory is synthetic.
#include <assert.h>
#include <stdio.h>
#include "drivers/gpu/output.h"
#include "../../display/canvas.h"
#include "ui/adapters/displays.h"
static struct {Display mode;} gpu_fb[DISPLAY_MAX];
static unsigned gpu_count=3;
#include "drivers/gpu/layout.h"

static UiMonitor head(unsigned id,int x,int y,unsigned w,unsigned h){
    return (UiMonitor){.id=id,.width=w,.height=h,.x=x,.y=y,.active=1,
                       .selectable=1,.primary=id==2};
}
static void arrange(UiMonitor a,UiMonitor b,UiMonitor c){
    // Enumerate out of spatial order. The connector index is not a neighbor.
    MonitorList list={.count=3,.index={0,1,2},.monitors={c,a,b}};
    for(unsigned i=0;i<list.count;i++){
        UiMonitor m=list.monitors[i];
        gpu_fb[i].mode=(Display){.width=m.width,.height=m.height,.pitch=m.width};
    }
    assert(apply_layout(&list,list.monitors,3)&&outputs.count==3);
}
static void move(int x,int y,int dx,int dy,int want_x,int want_y){
    int xx=x,yy=y;
    output_move(&xx,&yy,dx,dy);
    if(xx!=want_x||yy!=want_y)
        fprintf(stderr,"(%d,%d) + (%d,%d) -> (%d,%d), expected (%d,%d)\n",
                x,y,dx,dy,xx,yy,want_x,want_y);
    assert(xx==want_x&&yy==want_y);
}
int main(void){
    UiMonitor middle=head(2,0,0,1920,1080);
    arrange(head(1,-1280,0,1280,1024),middle,head(3,1920,0,1080,1920));
    Damage p;
    assert(ui_primary_rect(&p)&&p.x==1280&&p.y==0&&screen.width==4280);
    for(int y=0;y<1024;y++){
        move(1279,y,1,0,1280,y);
        move(1280,y,-1,0,1279,y);
        move(1200,y,2050,0,3250,y);
        move(3250,y,-2050,0,1200,y);
    }
    move(20,900,10000,0,4279,900);
    move(4200,900,-10000,0,0,900);
    move(1280,1024,-1,0,1280,1024);
    move(3200,1080,-1,0,3200,1080);
    puts("PASS mixed resolutions, same-row crossings and multi-monitor hops in both directions");

    // Both outer screens have pixels at y=300, but the centre starts at
    // 420. A large HID report must not jump across that empty desktop.
    arrange(head(1,-1280,-160,1280,1024),middle,head(3,1920,-420,1080,1920));
    assert(ui_primary_rect(&p)&&p.x==1280&&p.y==420&&screen.height==1920);
    int x,y;
    output_center(&x,&y);assert(x==2240&&y==960);
    move(1900,300,3,-8,x+3,y-8); // old pointer is outside after rearranging
    move(1279,419,1,0,1279,419);
    move(1279,420,1,0,1280,420);
    move(1280,1283,-1,0,1279,1283);
    move(1280,1284,-1,0,1280,1284);
    move(1200,300,2050,0,1279,300);
    move(3250,300,-2050,0,3200,300);
    move(1279,300,80,60,1279,360);
    move(3200,360,-80,-60,3200,300);
    move(1200,600,2050,0,3250,600);
    // A diagonal crosses only if the path reaches the shared part of
    // the edge. A valid destination alone cannot bypass a wall.
    move(1179,400,151,65,1330,465);
    move(1330,465,-151,-65,1179,400);
    move(1279,300,200,250,1279,550);
    puts("PASS staggered horizontal edges, sliding along walls and no tunnelling over empty rows");

    // Transpose the same problem. The top occupies [0,1600), the middle
    // [100,1380), and the bottom [20,1940) on the normalized x axis.
    arrange(head(1,-100,-900,1600,900),head(2,0,0,1280,720),head(3,-80,720,1920,1080));
    assert(ui_primary_rect(&p)&&p.x==100&&p.y==900&&screen.height==2700);
    for(int x=100;x<1380;x++){
        move(x,899,0,1,x,900);
        move(x,1620,0,-1,x,1619);
        move(x,850,0,900,x,1750);
        move(x,1750,0,-900,x,850);
    }
    move(99,899,0,1,99,899);
    move(1380,1620,0,-1,1380,1620);
    move(50,850,0,900,50,899);
    move(50,1750,0,-900,50,1620);
    move(50,899,30,45,80,899);
    move(1420,1620,-20,-75,1400,1620);
    puts("PASS vertical stacks, same-column crossings, signed origins and blocked gaps");
}
