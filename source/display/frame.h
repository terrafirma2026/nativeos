// Hardware-facing surface. All scene coordinates are in visible pixels.
#ifndef LAB_FRAME_H
#define LAB_FRAME_H
#include <stdint.h>
enum {DISPLAY_MAX=8,DISPLAY_LIMIT=16384};
typedef struct {
    uint32_t *pixels;
    uint32_t width,height,pitch;
    int red_first;
} Display;
static Display screen;
static inline int display_same(const Display *a,const Display *b){
    return a->pixels==b->pixels&&a->pitch==b->pitch&&a->width==b->width&&
           a->height==b->height&&a->red_first==b->red_first;
}
// The compositor consumes complete, 32-bit scanlines in either channel order.
static inline int display_geometry(unsigned w,unsigned h,unsigned pitch,uint64_t bytes){
    return w>=640&&h>=360&&w<=DISPLAY_LIMIT&&h<=DISPLAY_LIMIT&&pitch>=w&&(uint64_t)pitch*h*4<=bytes;
}
static inline uint32_t display_color(uint32_t rgb){
    return screen.red_first?((rgb>>16)|((rgb&255)<<16)|(rgb&0xff00)):rgb;
}
static inline uint32_t tint(uint32_t bg,uint32_t fg,unsigned a){
    unsigned k=256-a;
    return ((((fg&0xff00ff)*a+(bg&0xff00ff)*k)>>8)&0xff00ff)|
           ((((fg&0xff00)*a+(bg&0xff00)*k)>>8)&0x00ff00);
}
#endif
