// Shared telemetry snapshot and display primitives.
#ifndef LAB_PANEL_H
#define LAB_PANEL_H
#include <stdint.h>
#include "version.h"
#include "core/cpu/topology.h"
enum { BG=0x09111c, FG=0xeff5fc, BLUE=0x60c2ff,
       GREEN=0x56deb3, WARM=0xffbd70 };
// Bound the combined eight-window scene, including Store and two active
// timers. Boot and recovery retain their smaller canvas.
#define DISPLAY_OP_LIMIT 12288
#include "../../display/raster.h"
enum { HISTORY=PLOT_POINTS, MONITOR_CORES=4, MONITOR_ROWS=MONITOR_CORES+1 };
_Static_assert(MONITOR_ROWS<=(unsigned)PLOTS,"one plot per core plus RAM");
#include "network/phase.h"
typedef struct {
    uint8_t trace[CPU_LIMIT][HISTORY],job[CPU_LIMIT],points;
    uint32_t ip,mbps,mhz,temperature,freq_limit;
    uint64_t total[4],available[4];
    uint8_t drive[4],state[4];
    uint64_t ram[HISTORY],ram_free;
    NetPhase phase;
    int ssh,identify;
    int pointer,mx,my,buttons,pointer_step;
} Panel;
static inline void trace_load(Panel *p,unsigned i,unsigned load){
    uint8_t *line=p->trace[i];
    for(unsigned j=1;j<HISTORY;j++)line[j-1]=line[j];
    line[HISTORY-1]=load;
}
static int panel_valid;
static unsigned paint_charts;
// Peel two digits per step. Even UINT64_MAX leaves at most nine pairs.
static __attribute__((noinline)) char *number(char *p,uint64_t n){
    static const char pairs[]=
        "00010203040506070809101112131415161718192021222324"
        "25262728293031323334353637383940414243444546474849"
        "50515253545556575859606162636465666768697071727374"
        "75767778798081828384858687888990919293949596979899";
    if(n<10){*p++='0'+n;*p=0;return p;}
    char digits[18],*end=digits+sizeof digits,*q=end;
    while(n>=1000){
        q-=2;
        __builtin_memcpy(q,pairs+2*(n%100),2);
        n/=100;
    }
    unsigned v=n;
    if(v>=100){*p++='0'+v/100;v%=100;}
    __builtin_memcpy(p,pairs+2*v,2);
    p+=2;
    while(q!=end){
        __builtin_memcpy(p,q,2);
        p+=2;q+=2;
    }
    *p=0;return p;
}
static char *signed_number(char *p,int value){
    if(value<0)*p++='-';
    return number(p,value<0?0u-(unsigned)value:(unsigned)value);
}
static char *append_text(char *p,const char *s){
    while(*s)*p++=*s++;
    *p=0;return p;
}
static char *decimal(char *p,unsigned hundredths){
    p=number(p,hundredths/100);
    *p++='.';*p++='0'+hundredths/10%10;*p++='0'+hundredths%10;
    *p=0;return p;
}
static char *capacity(char *p,uint64_t bytes,unsigned volume){
    if(volume){
        p=number(p,(unsigned)((bytes+524288)>>20));
        return append_text(p," MiB");
    }
    p=decimal(p,(unsigned)((bytes*100+(1ULL<<29))>>30));
    return append_text(p," GiB");
}
static inline void note(const char *s){
    begin_frame();
    if(surface->valid){
        *recording=*canvas_visible();
        begin_layer();
    }
    box(80,839,1440,59,BG);
    label(80,878,1520,27,WARM,s);
    panel_valid=present_frame(0,raster_span);
}
static void draw_pointer(const Panel *p){
    begin_layer();
    if(p->pointer)emit_op(p->mx,p->my,15,21,POINTER,0,display_color(p->buttons?GREEN:FG));
}
#endif
