// Composition order for the firmware and the host fixtures.
#include "platform/profile.h"
#ifdef NATIVE_PORTABLE
extern int portable_live(void);
#define HOSTED_DESKTOP (portable_live()==LIVE_HOSTED)
#else
#define HOSTED_DESKTOP 0
#endif
#define NATIVE_MODE(suffix) (HOSTED_DESKTOP?NATIVE_VERSION "   /   Linux hosted" suffix:NATIVE_VERSION "   /   Bare metal" suffix)
#include "core/cpu/target.h"
// Favor size when composing the UI. Pixel processing and hardware drivers
// are outside this scope and retain the build's speed optimizations.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("Os")
#endif
#include "../adapters/displays.h"
#include "state.h"
#ifndef LIFE_NOW
#define LIFE_NOW() ui_ms()
#include "core/lifecycle.h"
#endif
static Activity tasks[APPS+1]; // Last slot owns the desktop compositor and input.
// Reuse the foreground load sample. No additional deadlines or IRQ work.
#if defined(NATIVE_OUTPUT) || defined(NATIVE_MULTIBOOT) || defined(NATIVE_ARM64)
static void task_sample(uint64_t now){
    static uint64_t previous;
    uint64_t span=now-previous;
    if(!span)return;
    for(int i=0;i<=APPS;i++)if(tasks[i].pid){
        if(previous&&span<=2*hz)life_sample(tasks+i,span);
        else{tasks[i].previous=tasks[i].ticks;tasks[i].percent100=0;}
    }
    previous=now;
}
#endif
static void app_closed(int id){
    desk.windows[id].visible=0;
    tasks[id].pid=0;
}
#include "../../apps/sandbox.h"
#ifdef NATIVE_ELAPSED_PINS_H
#include "../../apps/elapsed.h"
#endif
// One frame owns the command list. Save just the next row on an IRQ or
// deadline and resume the same window before accepting new input.
static FrameWork frame_work;
static int live_frames,body_row;
static inline int frame_ready(void){
    return !live_frames||(DISPLAY_WAKE()==frame_work.cursor.wake&&!DISPLAY_DUE());
}
static int body_pause(int next){
    if(frame_ready())return 0;
    body_row=next;
    return 1;
}
#include "../input/events.h"
#include "../input/text.h"
#include "../controls/layout.h"
#include "../controls/draw.h"
#include "../controls/edit.h"
#include "../controls/scroll.h"
#include "../controls/tree.h"
#include "../controls/menubar.h"
#include "../apps/files/browser.h"
#include "../controls/navigation.h"
#include "../windows/view.h"
#include "../apps/files/view.h"
#include "../apps/notepad/editor.h"
#include "../apps/notepad/menus.h"
#include "../apps/console/console.h"
#include "../adapters/inventory.h"
#include "../apps/settings/about.h"
#include "../apps/settings/displays.h"
#include "../apps/settings/devices.h"
#include "../apps/monitor/monitor.h"
#include "../apps/settings/actions.h"
#include "../apps/settings/view.h"
#include "../apps/window_menus.h"
#include "../apps/elapsed.h"
#include "../apps/sandbox.h"
#include "../apps/store.h"
#include "../apps/apps.h"
#include "../windows/frame.h"
#include "../windows/manager.h"
#include "../windows/navigation.h"
#include "background.h"
#include "power.h"
#include "menu.h"
#include "../input/keyboard.h"
#include "../input/mouse.h"
#include "../input/progress.h"
#include "shell.h"
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
