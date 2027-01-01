// Fixed scanout modes. Boards with multiple outputs share desktop layout.
#ifdef BOARD_OUTPUTS
#include "drivers/gpu/arm_layout.h"
#else
static unsigned ui_display_revision(void){return 1;}
static unsigned ui_monitors(UiMonitor *out){
    *out=(UiMonitor){.width=screen.width,.height=screen.height,.primary=1,.active=1,.id=1,.name="Boot framebuffer"};
    return 1;
}
static int ui_primary_rect(Damage *out){*out=(Damage){0,0,screen.width,screen.height};return 1;}
static int ui_arrange(const UiMonitor *out,unsigned count){return count==1&&out->primary;}
static void ui_detect(void){display_sync();}
static unsigned ui_modes(unsigned id,UiMode *out,unsigned *current){
    *out=(UiMode){screen.width,screen.height,0};*current=0;return id==1;
}
#endif
static unsigned ui_mode_trial(void){return 0;}
static int ui_try_mode(unsigned id,unsigned c,unsigned rev){(void)id;(void)c;(void)rev;return 0;}
static int ui_confirm_mode(int keep){(void)keep;return 0;}
