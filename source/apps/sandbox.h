// One private text-program slot. Its instructions only see a local register
// bank, a named event and seconds since launch. All resources stay in the
// host, including the key FIFO, the one-shot timer and the rendered frame.
#ifndef NATIVE_SANDBOX_H
#define NATIVE_SANDBOX_H
#include "napp.h"
static const char sandbox_example[]=
    "NAPP 1\n"
    "title Break timer\n"
    "line 1 Time remaining\n"
    "line 2 {0} s\n"
    "line 3 Space   Pause or resume\n"
    "line 4 Enter   Start another minute\n"
    "bar r0 60\n"
    "on open\n"
    "set r0 60\n"
    "after 1000\n"
    "on timer\n"
    "sub r0 1\n"
    "ifzero r0 1\n"
    "after 1000\n"
    "on space\n"
    "ifzero r0 5\n"
    "add r1 1\n"
    "mod r1 2\n"
    "after 1000\n"
    "ifzero r1 1\n"
    "cancel\n"
    "on enter\n"
    "set r0 60\n"
    "set r1 0\n"
    "after 1000\n";

typedef struct {
    char title[33],line[NAPP_ROWS][NAPP_TEXT+1];
    unsigned level,maximum,armed;
} SandboxView;
static SandboxView sandbox_view;
#ifdef NATIVE_TIMER_H
#ifdef NATIVE_X64_HOST
static void nx_local_close(void);
static int nx_local_event(unsigned event,unsigned age,NappResult *result);
#endif
enum { SANDBOX_KEYS=8, SANDBOX_UNCHANGED=-2 };
static struct {
    NativeTimer alarm;
    NappProgram program;
    NappState state;
    uint64_t started;
    uint8_t active,opening,due,armed,native,changed;
    uint8_t keys[SANDBOX_KEYS];
    unsigned head,count,dropped;
} sandbox;
static inline __attribute__((always_inline)) int sandbox_ready(void){
#ifdef NATIVE_NETWORK_H
    if(net_host.pending&&net_host.subscribed)return 1;
#endif
    return (sandbox.opening|sandbox.due|sandbox.count)!=0;
}
static void sandbox_alarm(NativeTimer *t,uint64_t late){
    (void)t;(void)late;
    sandbox.armed=0;
    sandbox.due=1;
}
static int sandbox_close(void){
    if(sandbox.active){
        timer_cancel(&sandbox.alarm);
#ifdef NATIVE_X64_HOST
        if(sandbox.native)nx_local_close();
#endif
        __builtin_memset(&sandbox,0,sizeof sandbox);
    }
    return 1;
}
static void sandbox_stop(void){
    sandbox_close();
    if(desk.owner==APP_SANDBOX){
        if(desk.menu==MENU_BAR||desk.menu==MENU_WINDOW)desk.menu=MENU_NONE;
        desk.drag=DRAG_NONE;
    }
    app_closed(APP_SANDBOX);
    desk.dirty=1;
}
static void sandbox_begin(void){
    sandbox_close();
    if(desk.windows[APP_SANDBOX].visible)life_start(tasks+APP_SANDBOX);
    sandbox.alarm.fire=sandbox_alarm;
    sandbox.active=sandbox.changed=1;
}
static void sandbox_activate(const NappProgram *program){
    sandbox_begin();
    sandbox.program=*program;
    sandbox.opening=1;
    nav_open(APP_SANDBOX);
}
static int sandbox_rearm(NappResult ms){
    if(ms==NA_KEEP_TIMER)return 1;
    if(ms==NA_CANCEL_TIMER&&sandbox.armed)timer_cancel(&sandbox.alarm);
    if(ms>0&&!timer_after_ms(ms,&sandbox.alarm)){sandbox_stop();return 0;}
    sandbox.armed=ms>0;
    return 1;
}
static void sandbox_dispatch(void){
    if(!sandbox.active)return;
    if(!hz){sandbox_stop();return;}
    unsigned event;
    uint64_t now=ordered_time();
    if(sandbox.opening){
        sandbox.started=now;
        event=NA_OPEN;sandbox.opening=0;
    }else if(sandbox.due){
        event=NA_TIMER;sandbox.due=0;
    }else if(sandbox.count){
        event=sandbox.keys[sandbox.head];
        sandbox.head=(sandbox.head+1)%SANDBOX_KEYS;sandbox.count--;
#ifdef NATIVE_NETWORK_H
    }else if(sandbox.native&&net_host.pending&&net_host.subscribed){
        net_host.pending=0;
        event=NW_NETWORK;
#endif
    }else return;
    LIFE_SCOPE(tasks+APP_SANDBOX);
    NappResult result;
    uint32_t age=(uint32_t)((now-sandbox.started)/hz);
    int stop;
#ifdef NATIVE_X64_HOST
    if(sandbox.native)stop=nx_local_event(event,age,&result);
    else
#endif
        stop=napp_event(&sandbox.program,&sandbox.state,event,age,&result);
    if(stop){sandbox_stop();return;}
    if(result==SANDBOX_UNCHANGED||!sandbox_rearm(result))return;
    sandbox.changed=1;
    if(shown(APP_SANDBOX))desk.dirty=1;
}
static void sandbox_snapshot(void){
    if(!sandbox.changed||!shown(APP_SANDBOX))return;
    sandbox.changed=0;
    const NappProgram *p=&sandbox.program;
    __builtin_memcpy(sandbox_view.title,p->title,sizeof p->title);
    if(sandbox.native)__builtin_memcpy(sandbox_view.line,p->line,sizeof p->line);
    else for(unsigned i=0;i<NAPP_ROWS;i++)napp_format(sandbox_view.line[i],p->line[i],&sandbox.state);
    sandbox_view.maximum=p->maximum;
    sandbox_view.level=sandbox.state.r[p->bar];
    sandbox_view.armed=sandbox.armed||sandbox.due;
}
static void sandbox_key(int k,int mods){
    if(k==HID_ESC){win_action(APP_SANDBOX,WIN_CLOSE);return;}
    if(!sandbox.active||(mods&(MOD_SHORTCUT|KEY_REPEAT)))return;
    static const int keys[]={0,0,HID_ENTER,HID_SPACE,HID_UP,HID_DOWN,HID_LEFT,HID_RIGHT};
    if(k==HID_KP_ENTER)k=HID_ENTER;
    for(unsigned i=NA_ENTER;i<NA_EVENTS;i++)if(k==keys[i]&&(sandbox.native||sandbox.program.block[i].count)){
        if(sandbox.count==SANDBOX_KEYS){sandbox.dropped++;return;}
        sandbox.keys[(sandbox.head+sandbox.count)%SANDBOX_KEYS]=i;
        sandbox.count++;
        return;
    }
}
#endif
#endif
