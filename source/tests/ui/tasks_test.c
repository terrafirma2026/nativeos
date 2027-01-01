#include "desktop_fixture.h"

int main(void){
    screen=(Display){calloc(1280*800,4),1280,800,1280,0};
    uint32_t *arena=malloc(canvas_bytes());assert(screen.pixels&&arena);
    canvas_init(arena);desktop_start();fixture_machine();
    nav_open(APP_NOTEPAD);
    app_key(APP_NOTEPAD,HID_A,0);assert(pad.dirty);
    unsigned pid=tasks[APP_NOTEPAD].pid;
    win_action(APP_NOTEPAD,WIN_MINIMIZE);
    nav_open(APP_NOTEPAD);assert(pid&&tasks[APP_NOTEPAD].pid==pid);
    assert(key_event(HID_ESC,MOD_CTRL|MOD_SHIFT)&&foreground()==APP_MONITOR);
    Bounds *b=&desk.windows[APP_MONITOR].b;
    monitor_key(HID_HOME,0);monitor_key(HID_DOWN,0);
    assert(task_selected()==APP_NOTEPAD);
    desk.borrowed=1;monitor_key(HID_DELETE,0);desk.borrowed=0;
    assert(!pad.prompt&&!local_key(HID_DELETE,0));
    monitor_key(HID_DELETE,0);
    assert(pad.prompt&&foreground()==APP_NOTEPAD&&tasks[APP_NOTEPAD].pid==pid);
    pad.prompt=pad.dirty=0;win_action(APP_NOTEPAD,WIN_CLOSE);
    nav_open(APP_NOTEPAD);nav_open(APP_MONITOR);
    assert(task_selected()<0&&tasks[APP_NOTEPAD].pid!=pid);
    monitor_key(HID_DELETE,0);assert(shown(APP_NOTEPAD));
    monitor_click(*b,b->x+SIDE+55,b->y+TM_LIST+TM_ROW*2+8);
    assert(task_selected()==APP_NOTEPAD);
    monitor_click(*b,b->x+b->w-90,b->y+APP_TOP+24);
    assert(!shown(APP_NOTEPAD)&&!tasks[APP_NOTEPAD].pid);
    monitor_key(HID_END,0);assert(task_selected()==APPS);
    monitor_key(HID_DELETE,0);assert(tasks[APPS].pid);
    b->w=WIN_MIN_W;b->h=WIN_MIN_H;
    for(int i=0;i<TM_PAGES;i++){
        assert(task_view.page==i);
        desktop_draw();assert(panel_valid);
        if(i==TM_DRIVERS){
            assert(pci_reads);
            monitor_key(HID_END,0);
            desktop_draw();assert(usb_reads&&panel_valid);
            mock_slots=mock_count=0;
            assert(!app_scroll(APP_MONITOR).top);
        }
        monitor_key(HID_RIGHT,0);
    }
    assert(task_view.page==TM_PROCESSES);
    monitor_click(*b,b->x+20,b->y+APP_TOP+56);
    assert(task_view.page==TM_PERFORMANCE);
    monitor_key(HID_ESC,0);assert(!tasks[APP_MONITOR].pid);
    free(arena);free(screen.pixels);
    puts("PASS Task Manager pages, safe close, stale PID, resize and unplug");
}
