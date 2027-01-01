#include "desktop_fixture.h"
static void mouse_at(int x,int y,int down){
    mouse_event((UiInput){.x=x,.y=y,.buttons=down});
}
static void click_rect(Bounds r){
    int x=r.x+r.w/2,y=r.y+r.h/2;
    mouse_at(x,y,1);mouse_at(x,y,0);
}
static Bounds body(void){return settings_body(desk.windows[APP_SETTINGS].b);}
static void redraw(void){
    desktop_draw();assert(panel_valid&&desk.errors==0);
}
static Bounds saver_button(void){
    return button_rect(display_controls(body(),1),settings_actions[SCREEN_SAVER].bounds);
}
static void test_screen_saver(void){
    Window *w=desk.windows+APP_SETTINGS;
    Bounds old=w->b;
    w->b=(Bounds){40,20,WIN_MIN_W,WIN_MIN_H};
    Bounds r=saver_button(),b=body();
    assert(contains(b,r.x,r.y)&&contains(b,r.x+r.w-1,r.y+r.h-1));
    assert(!desk.blank_minutes&&blank_minutes_valid(0));
    assert(!blank_minutes_valid(3)&&!blank_minutes_valid(61)&&!blank_minutes_valid(256));
    key_event(HID_B,KEY_REPEAT);key_event(HID_B,MOD_CTRL);
    click_rect((Bounds){r.x-1,r.y,1,1});assert(!desk.blank_minutes);
    const unsigned minutes[]={1,2,5,10,15,30,60,0};
    for(unsigned i=0;i<sizeof minutes/sizeof *minutes;i++){
        if(i&1)key_event(HID_B,0);else click_rect(r);
        assert(desk.blank_minutes==minutes[i]&&blank_minutes_valid(minutes[i]));
        if(minutes[i]==60)redraw();
    }
    w->b=old;
    puts("PASS screen saver intervals, compact controls, keyboard, mouse and Off");
}
static void test_modes(void){
    mock_mode_head=10;
    mock_modes[0]=(UiMode){1920,1080,60000};
    mock_modes[1]=(UiMode){1280,720,0};
    mock_modes[2]=(UiMode){1920,1080,144000};
    mock_modes[3]=(UiMode){1920,1080,59940};
    mock_modes[4]=mock_modes[3];
    mock_mode_count=5;mock_revision++;device_sync();
    char rate[40];mode_rate(rate,59940);assert(!strcmp(rate,"59.94 Hz"));
    mode_rate(rate,60000);assert(!strcmp(rate,"60 Hz"));
    mode_rate(rate,23976);assert(!strcmp(rate,"23.976 Hz"));
    mode_rate(rate,0);assert(!strcmp(rate,"Default"));
    Bounds bar=display_controls(body(),0);
    assert(timing.count==5&&!mode_pending());
    key_event(HID_H,MOD_SHIFT);assert(timing.choice==3);
    key_event(HID_V,0);assert(timing.choice==1);
    key_event(HID_H,0);assert(timing.choice==1&&displays.message);
    click_rect(button_rect(bar,mode_buttons[MODE_RES_NEXT]));
    assert(timing.choice==0&&!mode_pending());
    click_rect(button_rect(bar,mode_button(bar,MODE_HZ_NEXT)));assert(timing.choice==2);
    mock_refused=1;key_event(HID_ENTER,0);assert(!mock_trial&&displays.message);
    mock_refused=0;
    click_rect(button_rect(bar,mode_button(bar,MODE_TRY)));
    assert(mock_trial==15&&timing.remaining==15&&mock_current==2);
    redraw();
    mock_trial=8;device_sync();assert(timing.remaining==8&&desk.dirty);
    select_section(SEC_DEVICES);
    assert(desk.section==SEC_DISPLAY&&!settings_enabled(NAV_ACTION));
    click_rect(button_rect(body(),display_buttons[DISP_DETECT]));assert(!mock_detected);
    click_rect(saver_button());key_event(HID_B,0);assert(!desk.blank_minutes);
    key_event(HID_K,KEY_REPEAT);key_event(HID_H,0);key_event(HID_ENTER,0);
    assert(!mock_keep&&mock_trial&&timing.choice==2);
    mock_refused=1;key_event(HID_K,0);assert(mock_trial&&displays.message);mock_refused=0;
    key_event(HID_ESC,0);assert(!mock_trial&&!mock_current&&!timing.remaining);
    key_event(HID_H,0);key_event(HID_ENTER,0);
    click_rect(button_rect(bar,mode_buttons[MODE_KEEP]));
    assert(mock_keep==1&&mock_current==2&&!mock_trial);
    key_event(HID_H,0);key_event(HID_ENTER,0);assert(mock_trial);
    click_rect(button_rect(bar,mode_buttons[MODE_REVERT]));
    assert(!mock_trial&&mock_current==2);
    key_event(HID_H,0);key_event(HID_ENTER,0);assert(mock_trial);
    assert(ui_confirm_mode(0));device_sync();assert(!timing.remaining&&mock_current==2);
    key_event(HID_H,0);key_event(HID_ENTER,0);assert(mock_trial);
    assert(settings_close()&&!timing.remaining&&!mock_trial&&mock_current==2);
    key_event(HID_H,0);assert(mode_pending());
    mock_revision++;mode_apply();assert(!mode_pending()&&!mock_trial);
    key_event(HID_RIGHT,0);key_event(HID_H,0);assert(!timing.count&&displays.message);
    key_event(HID_LEFT,0);assert(timing.count==5);
    mock_current=0;mock_mode_count=0;mock_revision++;device_sync();
    for(int width=512;width<900;width++){
        Bounds base={40,30,width,258};
        for(int action=0;action<=MODE_TRY;action++){
            Bounds r=button_rect(base,mode_button(base,action));
            assert(r.x>=base.x&&r.x+r.w<=base.x+base.w);
            if(action<MODE_TRY)assert(r.x+r.w<button_rect(base,mode_button(base,action+1)).x);
        }
    }
    puts("PASS per-output modes, paired refresh rates, stale and busy rejection, Keep, Revert and timeout");
}
static void test_layout(void){
    char value[64];
    assert(displays.count==4&&!displays.selected);
    display_mode(value,displays.list);
    assert(!strcmp(value,"1920 x 1080   16:9   EDID 60 Hz"));
    assert(!strcmp(display_role(displays.list+2),"Mirrored"));
    assert(!strcmp(display_role(displays.list+3),"Connected, inactive"));
    DisplayMap map=display_map(body());
    assert(map.active==2);
    Bounds a=map.tile[0],b=map.tile[1];
    // One scale factor for both dimensions.
    assert(a.w>b.w&&a.h>b.h&&abs(9*a.w-16*a.h)<14&&abs(3*b.w-4*b.h)<5);
    for(int i=0;i<4;i++){
        Bounds t=map.tile[i];
        assert(contains(map.area,t.x,t.y)&&contains(map.area,t.x+t.w-1,t.y+t.h-1));
    }
    click_rect(button_rect(body(),display_buttons[DISP_DETECT]));assert(mock_detected==1);
    click_rect(map.tile[2]);assert(displays.selected==2&&!desk.drag);
    key_event(HID_M,0);assert(!mock_applied);
    click_rect(map.tile[3]);assert(displays.selected==3&&!desk.drag);
    key_event(HID_ENTER,0);assert(!mock_applied);
    click_rect(b);assert(displays.selected==1&&!mock_applied);
    int x=b.x+b.w/2,y=b.y+b.h/2;
    mouse_at(x,y,1);assert(desk.drag==DRAG_MONITOR&&!local_mouse((UiInput){0}));
    mouse_at(a.x-b.w/2,y,1);assert(!mock_applied);
    redraw();
    key_event(HID_ESC,0);mouse_at(x,y,0);assert(!desk.drag&&!mock_applied);
    mouse_at(x,y,1);mouse_at(a.x-b.w/2,y,0);
    assert(!desk.drag&&mock_applied==1&&mock_outputs[1].x==-1280&&!mock_outputs[1].y);
    assert(displays.list[1].x==-1280);
    key_event(HID_UP,MOD_SHIFT);assert(mock_outputs[1].y==-960);
    key_event(HID_RIGHT,MOD_SHIFT);assert(mock_outputs[1].x==1920&&!mock_outputs[1].y);
    key_event(HID_RIGHT,0);assert(displays.selected==2);
    key_event(HID_LEFT,0);assert(displays.selected==1);
    mock_refused=1;
    key_event(HID_M,0);assert(displays.message&&mock_outputs[0].primary);
    mock_refused=0;
    click_rect(button_rect(display_controls(body(),0),display_buttons[DISP_MAKE]));
    assert(mock_outputs[1].primary&&!mock_outputs[0].primary&&!mock_outputs[1].x);
    assert(mock_outputs[0].x==-1920&&!displays.message);
    puts("PASS proportional display map, physical edges, mouse capture, keyboard docking and primary selection");
}
static void test_hotplug(void){
    DisplayMap map=display_map(body());
    Bounds a=map.tile[0];
    mouse_at(a.x+8,a.y+8,1);assert(desk.drag==DRAG_MONITOR);
    unsigned old=mock_applied;
    mock_outputs[0]=mock_outputs[1];mock_heads=1;mock_revision++;
    device_sync();mouse_at(a.x+120,a.y+8,0);
    assert(!desk.drag&&mock_applied==old&&!displays.selected&&displays.count==1);
    assert(displays.list[0].id==11&&displays.list[0].primary);
    nav_open(GO_SETTINGS+SEC_DEVICES);
    uint64_t k=HW_MONITOR_KEY|11;
    tree_index(&manager.tree,k);
    assert(tree_value(&manager.tree)==k&&device_monitor(k));
    char name[48];device_label(k,name,sizeof name);assert(!strcmp(name,"DisplayPort B"));
    redraw();
    mock_outputs[1]=mock_outputs[0];mock_outputs[0].id=54;
    mock_outputs[0].primary=0;mock_outputs[0].active=0;mock_heads=2;mock_revision++;
    device_sync();assert(tree_value(&manager.tree)==k);
    mock_heads=1;mock_revision++;device_sync();
    assert(!device_monitor(k)&&tree_value(&manager.tree)==HW_MONITORS);
    mock_heads=0;mock_revision++;device_sync();
    assert(!displays.count);redraw();
    nav_open(GO_SETTINGS+SEC_DISPLAY);redraw();
    key_event(HID_M,0);key_event(HID_RIGHT,0);assert(mock_applied==old);
    puts("PASS pending drag cancelled on detach, stable monitor IDs, Device Manager and empty display state");
}
static void test_scale(void){
    mock_outputs[0]=(UiMonitor){.id=1,.width=1080,.height=1920,.primary=1,.active=1};
    mock_heads=1;
    display_reflow();
    assert(desktop_area().w==1080&&desktop_area().h==1920-BAR_H);
    // A second screen to the left changes the origin, never the pixel scale.
    mock_outputs[1]=(UiMonitor){.id=2,.x=-1920,.width=1920,.height=1080,.active=1};
    mock_heads=2;
    screen.width=3000;screen.height=1920;display_reflow();
    Bounds shifted=desktop_area();
    assert(shifted.x==1920&&shifted.w==1080&&desktop_width==3000);
    assert(icon_at(shifted,grid_x(1920+ICON_LEFT),grid_y(ICON_TOP))==0);
    mock_heads=0;
    static const int modes[][2]={{640,360},{800,600},{1024,768},{1366,768},{1920,1080},
                                  {1080,1920},{3440,1440},{3840,2160},{5120,1440}};
    for(unsigned i=0;i<sizeof modes/sizeof *modes;i++){
        screen.width=modes[i][0];screen.height=modes[i][1];
        display_reflow();
        assert(desktop_width>=1024&&desktop_height>=600);
        assert(desktop_view.w*9==desktop_view.h*16);
        if(screen.width>=1024&&screen.height>=600){
            assert(desktop_width==modes[i][0]&&desktop_height==modes[i][1]);
            assert(grid_x(101)==101&&grid_y(101)==101);
        }
        Bounds b=icon_bounds(1);
        assert(icon_at(desktop_area(),b.x,b.y)==1);
        assert(icon_at(desktop_area(),b.x+b.w,b.y)==-1);
    }
    screen.width=1920;screen.height=1080;display_reflow();
    Bounds area=desktop_area();
    assert(displays.scale==100&&area.w==1920&&area.h==1080-BAR_H);
    // A mode trial can temporarily need a smaller scale. Keep the saved request.
    displays.scale=150;
    screen.width=800;screen.height=600;display_reflow();
    assert(displays.scale==150&&desktop_width>=1024&&desktop_height>=600);
    screen.width=1920;screen.height=1080;display_reflow();
    assert(desktop_width==1280&&desktop_height==720);
    displays.scale=100;display_reflow();
    display_scale(-25);
    assert(displays.scale==75&&desktop_width==2560&&desktop_height==1440);
    display_scale(25);
    Window *w=desk.windows+APP_SETTINGS;
    w->b.x=area.w-w->b.w;w->b.y=area.h-w->b.h;
    desktop_mouse(900,300,0,0);
    key_event(HID_EQUAL,0);
    assert(displays.scale==125&&desktop_width==1536&&desktop_height==864);
    assert(desk.queue[desk.head].x>=grid_x(900)-1&&desk.queue[desk.head].x<=grid_x(900)+1);
    assert(w->b.x+w->b.w<=desktop_width&&w->b.y+w->b.h<=task_y);
    key_event(HID_F10,0);key_event(HID_KP_PLUS,0);
    assert(w->full&&w->b.w==desktop_area().w&&displays.scale==150);
    key_event(HID_KP_PLUS,0);assert(displays.scale==175);
    key_event(HID_KP_PLUS,0);assert(displays.scale==175);
    key_event(HID_KP_MINUS,0);assert(displays.scale==150);
    key_event(HID_F10,0);assert(!w->full&&w->b.x+w->b.w<=desktop_area().w);
    key_event(HID_KP_MINUS,0);key_event(HID_MINUS,0);assert(displays.scale==100);
    w->b=(Bounds){40,20,WIN_MIN_W,WIN_MIN_H};
    mock_heads=DISPLAY_MAX;
    for(unsigned i=0;i<DISPLAY_MAX;i++)mock_outputs[i]=(UiMonitor){.id=i+1,.name="HDMI"};
    mock_revision++;device_sync();redraw();
    DisplayMap map=display_map(body());
    for(unsigned i=0;i<DISPLAY_MAX;i++){
        Bounds t=map.tile[i];
        assert(contains(map.area,t.x,t.y)&&contains(map.area,t.x+t.w-1,t.y+t.h-1));
    }
    puts("PASS desktop scaling, queued input remap, maximized restore and eight outputs at minimum window size");
}
int main(void){
    screen=(Display){calloc(3200*1080,4),3200,1080,3200,0};
    uint32_t *arena=malloc(canvas_bytes());assert(screen.pixels&&arena);
    canvas_init(arena);
    mock_outputs[0]=(UiMonitor){10,1920,1080,60,0,0,1,1,1,0,"DisplayPort A"};
    mock_outputs[1]=(UiMonitor){11,1280,960,60,1920,0,0,1,1,0,"DisplayPort B"};
    mock_outputs[2]=(UiMonitor){12,1920,1080,60,0,0,0,1,0,1,"HDMI C"};
    mock_outputs[3]=(UiMonitor){.id=13,.name="HDMI D"};
    mock_heads=4;mock_revision++;
    desktop_start();nav_open(GO_SETTINGS+SEC_DISPLAY);redraw();
    test_screen_saver();test_modes();test_layout();test_hotplug();test_scale();
    free(screen.pixels);free(arena);
}
