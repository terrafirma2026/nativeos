#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#define PANEL_TEST
#include "../../boot/x86/efi/menu/menu.c"

static void render(unsigned w,unsigned h,int rgb){
    unsigned pitch=w+7;
    uint32_t *pixels=calloc(pitch*h,sizeof(*pixels));
    assert(pixels);
    screen=(Display){pixels,w,h,pitch,rgb};
    Canvas canvas;
    canvas_init((uint32_t*)&canvas);
    int y=dy(SETUP_FIRST+58+2*SETUP_STEP+50);
    unsigned mid=y*pitch+w/2;
    setup_paint(&lab_menu,0,2,0);
    assert(canvas.valid&&pixels[mid]==display_color(0xff9754));
    writes=0;
    setup_paint(&lab_menu,0,2,0);
    assert(!writes);
    setup_paint(&lab_menu,BOOT_FPS+1,2,0);
    assert(writes&&writes<w*h/8&&pixels[mid]==display_color(0x283c54));
    setup_paint(&lab_menu,0,0,1);
    assert(pixels[mid]==display_color(0x0b1526));
    for(unsigned row=0;row<h;row++)for(unsigned x=w;x<pitch;x++)assert(!pixels[row*pitch+x]);
    free(pixels);
}
int main(void){
    render(640,360,1);
    render(1280,720,0);
    render(2560,1080,1);
    assert(lab_menu.count==2&&setup_pick(&lab_menu,0,'\r')=='N'&&setup_pick(&lab_menu,1,'\r')=='W');
    assert(setup_pick(&lab_menu,1,'1')=='N'&&setup_pick(&lab_menu,0,'2')=='W');
    assert(!setup_pick(&lab_menu,0,'U')&&!setup_pick(&lab_menu,0,'?')&&setup_pick(&lab_menu,0,27)==27);
    puts("PASS shared chooser, two-second countdown, idle and partial frames, RGB, pitch and ultrawide");
}
