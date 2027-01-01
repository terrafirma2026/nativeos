#include "pointer.h"
enum { FRAME_BAR=1,FRAME_TRAY,FRAME_ICONS,FRAME_WINDOWS,FRAME_BODY,
       FRAME_OVERLAY,FRAME_DAMAGE,FRAME_PIXELS,FRAME_POINTER };
static int frame_item;
static void desktop_present(int result){
    if(result<0){if(desk.frame!=FRAME_POINTER)desk.frame=FRAME_PIXELS;return;}
    desk.frame=0;
    panel_valid=result;
    if(panel_valid)graphics_present();
#ifdef NATIVE_TRACE
    if(panel_valid)trace_end(TR_POINTER,capture.pointer);
    capture.pointer=0;
#endif
    if(panel_valid)desk.presents++;else desk.errors++;
}
// Record the next scene in small pieces. A pending frame holds the input
// queue until presentation, and later invalidations stay in desk.dirty.
static void desktop_resume(void){
    LIFE_SCOPE(tasks+APPS);
    frame_work.cursor.wake=DISPLAY_WAKE();
    if(desk.frame==FRAME_POINTER){desktop_present(motion_continue());return;}
    if(desk.frame==FRAME_PIXELS){
        desktop_present(present_continue(&frame_work,raster_span,live_frames));
        return;
    }
    if(live_frames&&DISPLAY_DUE())return;
    do{
        switch(desk.frame){
        case FRAME_BAR:
            begin_frame();
            viewport=desktop_view;
            desktop_bar();
            desk.frame=FRAME_TRAY;
            break;
        case FRAME_TRAY:
            desktop_tray();
            frame_item=0;
            desk.frame=FRAME_ICONS;
            break;
        case FRAME_ICONS:
            if(frame_item<desktop_entries()){
                desktop_icon(frame_item++);
                break;
            }
            viewport=desktop_view;
            frame_item=0;
            for(int j=APPS-1;j>=0;j--){
                int id=desk.order[j];
                if(shown(id)&&desk.windows[id].full){frame_item=j;break;}
            }
            desk.frame=FRAME_WINDOWS;
            break;
        case FRAME_WINDOWS:
            while(frame_item<APPS&&!shown(desk.order[frame_item]))frame_item++;
            if(frame_item==APPS){desk.frame=FRAME_OVERLAY;break;}
            int id=desk.order[frame_item];
            window_frame(id,desk.windows[id].b,foreground()==id);
            body_row=0;
            desk.frame=FRAME_BODY;
            break;
        case FRAME_BODY:{
            int app=desk.order[frame_item];
            LifeScope parent=life_enter(tasks+app);
            int complete=apps[app].body(desk.windows[app].b);
            life_leave(&parent);
            if(!complete)return;
            frame_item++;
            desk.frame=FRAME_WINDOWS;
            break;
        }
        case FRAME_OVERLAY:
            draw_popup();power_draw();viewport=(Damage){0};draw_pointer(&panel);
            desk.frame=FRAME_DAMAGE;
            break;
        case FRAME_DAMAGE:
            desktop_present(present_start(&frame_work,!panel_valid,raster_span,live_frames));
            return;
        }
    }while(frame_ready());
}
static void desktop_flush(void){
    if(!desk.showing)return;
    if(desk.frame){desk.dirty=1;return;}
    if(!graphics_begin()){if(!desk.dirty)desk.dirty=1;return;}
    frame_work.cursor=(StripCursor){0};
#ifdef NATIVE_TIMER_H
    sandbox_snapshot();
#endif
#ifdef NATIVE_ELAPSED_HOST_H
    elapsed_snapshot();
#endif
    store_snapshot();
    int motion=desk.dirty==POINTER_ONLY;
    desk.dirty=0;
#ifdef NATIVE_SAVER_H
    // Let graphics_begin service hotplug even while blank. Switch only between
    // complete frames, and invalidate the scene on both scanout pages.
    if(saver.drawn!=saver.blank){
        saver.drawn=saver.blank;
        surface->initialized=surface->valid=panel_valid=0;
    }
    if(saver.blank){
        if(surface->valid&&panel_valid)return;
        begin_frame();
        emit_op(0,0,screen.width,screen.height,FILL,0,0);
        desk.frame=FRAME_DAMAGE;
        desktop_resume();
        return;
    }
#endif
    if(motion&&motion_start())desk.frame=FRAME_POINTER;
    else{pages_match=0;desk.frame=FRAME_BAR;}
    desktop_resume();
}
// Explicit redraw requests (for example a link change) supersede queued motion.
static void desktop_draw(void){
    desk.dirty=1;
    desktop_flush();
}

// Power messages take ownership of the scene buffers. An I/O completion
// during shutdown must never resume a cursor into the replaced scene.
static inline void desktop_quiesce(void){
    wireless_cancel();
    graphics_shutdown();
    if(desk.frame>=FRAME_PIXELS)panel_valid=0;
    desk.showing=desk.frame=0;
    viewport=(Damage){0};
}

static void desktop_start(void){
    life_start(tasks+APPS);
    display_reflow();
    Bounds area=desktop_area();
    for(int i=0;i<APPS;i++){
        Bounds b=apps[i].initial;
        if(b.x<0)b.x=(area.w-b.w)/2;
        if(b.y<0)b.y=(area.h-b.h)/2;
        b.x=area.x+clamp_value(b.x,1,area.w-b.w-1);
        b.y=area.y+clamp_value(b.y,1,area.h-b.h-1);
        desk.order[i]=i;desk.windows[i].b=b;
    }
    desk.icon=-1;desk.locks=LOCK_NUM;
    desk.last_row=desk.last_win=desk.last_section=desk.next_section=-1;
    desk.wall=surface->base;desk.solid=!desk.wall;
    desk.showing=1;
    apps_start();
    ui_metrics();
}

enum { INPUT_BATCH=8 };
// A suspended UI action can borrow the renderer and return mid-build.
// Discard its unsubmitted commands before another action changes window
// order or geometry. A pixel pass already owns immutable scenes and must finish.
static inline void desktop_reclaim(void){
    if(desk.frame&&desk.frame<FRAME_PIXELS){
        desk.frame=0;
        viewport=(Damage){0};
        desk.dirty=1;
    }
}
static void dispatch_input(void){
    LIFE_SCOPE(tasks+APPS);
    UiInput e=desk.queue[desk.head];
#ifdef NATIVE_TRACE
    if(!e.key&&!capture.pointer)capture.pointer=pointer_stamps[desk.head];
#endif
    desk.head=(desk.head+1)%INPUT_QUEUE;
    int repaint=1;
    if(e.key)repaint=key_event(e.key,e.mods);
    else{
        int motion=!e.buttons&&!desk.buttons&&!e.wheel&&!desk.drag;
        int menu=desk.menu,item=desk.item,tab=desk.tab;
        mouse_event(e);
        if(motion&&menu==desk.menu&&item==desk.item&&tab==desk.tab){
            if(!desk.dirty)desk.dirty=POINTER_ONLY;
            repaint=0;
        }
    }
    desktop_reclaim();
    if(desk.lost_pointer&&desk.head==desk.tail){
        desk.buttons=panel.buttons;desk.drag=DRAG_NONE;desk.lost_pointer=0;repaint=1;
    }
    if(repaint)desk.dirty=1;
    desk.events++;
}
// No volume refresh, command execution or hardware programming here.
// One frame per batch. Never bypass an event that needs the normal stack.
static inline int desktop_progress(void){
    if(graphics_switching())return 0;
    if(desk.frame){desktop_resume();return desk.frame;}
    if(desk.head==desk.tail&&!paint_charts&&!about.next)return 0;
    if(!desk.showing||desk.requested||(desk.dispatching&&power_dialog.request))return 0;
    unsigned budget=INPUT_BATCH;
    int repaint=desk.dispatching&&desk.dirty;
    desk.borrowed=1;
    while(desk.head!=desk.tail&&budget&&local_input(desk.queue[desk.head])){
        dispatch_input();
        budget--;
    }
    if(!desk.dispatching)apps_after_input();
    // Retain the caller's invalidation across a partially filled list.
    if(paint_charts||(desk.dirty&&(!repaint||budget!=INPUT_BATCH))){
        if(paint_charts)desk.dirty=1;
        paint_charts=0;desktop_flush();
    }
    if(repaint)desk.dirty=1;
    desk.borrowed=0;
    return desk.frame||(!budget&&desk.head!=desk.tail&&local_input(desk.queue[desk.head]));
}
static void desktop_tick(void){
    if(graphics_switching())return;
    if(desk.frame){
        desktop_resume();
        if(desk.frame)return;
    }
    desk.dispatching=1;
    desk.action=0;
    if(desk.requested){
        int r=desk.requested;desk.requested=0;
        if(!power_dialog.request)nav_request(r);
        desktop_reclaim();
        desk.dirty=1;
    }
    if(desk.media&&ws_idle()){
        desk.media=0;
        apps_media_changed();
    }else if(shown(APP_SETTINGS))device_sync();
    desktop_reclaim();
    for(unsigned i=0;i<INPUT_BATCH&&desk.head!=desk.tail;i++){
        dispatch_input();
        if(graphics_switching())break;
    }
    if(desk.head!=desk.tail)desk.action=ACTION_READY;
    apps_after_input();
    if(sound.listening&&(foreground()!=APP_SETTINGS||desk.section!=SEC_SOUND)){
        sound_action(SOUND_CLOSE,1,0);
        desktop_reclaim();
    }
    if(desk.dirty)desktop_flush();
    desk.dispatching=0;
}
