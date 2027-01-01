// Linux only supplies a framebuffer and a VT. All pixels use the NativeOS compositor.
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#define DISPLAY_OP_LIMIT 2048
#include "../../display/panel.h"

static size_t length;
int view_open(void){
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    int fd=open("/dev/fb0",O_RDWR|O_CLOEXEC);
    if(fd<0)return 0;
    void *pixels=MAP_FAILED;
    if(!ioctl(fd,FBIOGET_FSCREENINFO,&f)&&!ioctl(fd,FBIOGET_VSCREENINFO,&v)&&
       f.type==FB_TYPE_PACKED_PIXELS&&f.visual==FB_VISUAL_TRUECOLOR&&
       v.bits_per_pixel==32&&v.red.length==8&&v.green.length==8&&v.blue.length==8&&
       !v.red.msb_right&&!v.green.msb_right&&!v.blue.msb_right&&v.green.offset==8&&
       ((!v.red.offset&&v.blue.offset==16)||(v.red.offset==16&&!v.blue.offset))&&
       !v.xoffset&&!v.yoffset&&!(f.line_length%4)&&
       display_geometry(v.xres,v.yres,f.line_length/4,f.smem_len)){
        length=f.line_length*v.yres;
        pixels=mmap(NULL,length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    }
    close(fd);
    if(pixels==MAP_FAILED)return 0;
    if(ioctl(0,KDSETMODE,KD_GRAPHICS)){munmap(pixels,length);return 0;}
    static Canvas canvas;
    screen=(Display){pixels,v.xres,v.yres,f.line_length/4,!v.red.offset};
    canvas_init((uint32_t*)&canvas);
    return 1;
}
void view_close(void){
    if(!surface)return;
    surface=NULL;
    munmap(screen.pixels,length);
    ioctl(0,KDSETMODE,KD_TEXT);
}
void view_draw(const char *title,const char *const *lines,unsigned count){
    if(!surface)return;
    setup_header(title,20);
    for(unsigned i=0;i<count;i++){
        int y=SETUP_FIRST+36*i;
        const char *line=lines[i];
        begin_layer();
        if(*line=='>')setup_highlight(y);
        unsigned ink=*line=='>'?0xffffff:0xc7d5ea;
        if(*setup_line(y,line,ink)){
            viewport=(Damage){0};
            view_close(); // Never accept a clipped confirmation.
            return;
        }
    }
    if(!setup_present())view_close();
}
