#ifndef NATIVE_UI_DISPLAYS_H
#define NATIVE_UI_DISPLAYS_H
// Snapshot of connected outputs. Coordinates are signed pixels relative
// to the primary. Connector IDs survive rescans and array reordering.
#include "../../display/frame.h"
typedef struct {
    unsigned id,width,height,hz;
    int x,y,primary,active,selectable,mirrored;
    char name[32];
} UiMonitor;
static inline int display_independent(const UiMonitor *m){
    return m->active&&!m->mirrored&&m->width&&m->height;
}
#ifdef BOARD_DISPLAY_ADAPTER
static void save_display(void);
static const char *settings_warning;
#endif
static unsigned ui_display_revision(void);
static unsigned ui_monitors(UiMonitor *out);
static int ui_arrange(const UiMonitor *out,unsigned count);
static void ui_detect(void);
// Unlike UiMonitor coordinates this rectangle is in framebuffer pixels.
static int ui_primary_rect(Damage *out);
// A mode is an atomic timing choice, scoped to an output and a snapshot.
// A zero rate means the driver cannot specify a refresh for this mode.
enum {UI_MODE_MAX=48};
typedef struct {unsigned width,height,millihz;} UiMode;
static unsigned ui_modes(unsigned id,UiMode *out,unsigned *current);
static int ui_try_mode(unsigned id,unsigned choice,unsigned revision);
static int ui_confirm_mode(int keep);
static unsigned ui_mode_trial(void);
#endif
