// The Live and installed profiles share the same CPU controls.
#define NATIVE_PORTABLE 1
#include "../ui/desktop_fixture.h"
static int live;
int portable_live(void){return live;}
static const char *command(const char *s){
    copy_text(term.input,sizeof term.input,s);
    terminal_run();
    return term.lines[(term.written-1)%96];
}
int main(void){
    for(int i=0;i<APPS;i++){desk.order[i]=i;desk.windows[i].b=apps[i].initial;}
    for(live=0;live<2;live++){
        nav_open(GO_SETTINGS+SEC_CPU);
        Bounds b=desk.windows[APP_SETTINGS].b,body=settings_body(b);
        // A stale value must never enable the old shortcuts or hit targets.
        panel.freq_limit=0;desk.last_target=2200;
        for(int i=0;i<SETTING_ACTIONS;i++)
            if(settings_visible(i))assert(i==CPU_MONITOR);
        settings_key(HID_LEFT,0);settings_key(HID_RIGHT,0);settings_key(HID_M,0);
        settings_click(b,body.x+260,body.y+160);
        assert(desk.last_target==2200);
        settings_click(b,body.x+360,body.y+160);
        assert(foreground()==APP_MONITOR);
        panel.mhz=1875;panel.temperature=43;
        assert(!strcmp(command("freq"),"Core 0   1875 MHz   /   43 C"));
        assert(strstr(command("freq max"),"read-only"));
        assert(strstr(command("freq 800"),"read-only"));
        assert(desk.last_target==2200);
        panel.mhz=panel.temperature=0;
        assert(!strstr(command("cpu"),"0 MHz"));
        int row=term.written;
        command("help");
        assert(strstr(term.lines[row+1],"freq")&&!strstr(term.lines[row+1],"max"));
        panel.freq_limit=100;
        assert(strstr(command("freq 50%"),"Target 50%"));
        assert(strstr(command("freq 3100"),"unavailable"));
        settings_key(HID_RIGHT,0);assert(desk.last_target==55);
        assert(strstr(command("freq max"),"Target 100%"));
    }
    puts("PASS Live and installed CPU controls, Monitor, percent requests and unsupported hardware");
}
