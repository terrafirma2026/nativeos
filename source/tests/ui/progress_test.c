// Borrow the same cached desktop and queue used while a real control
// transaction is suspended. Fixture methods reject I/O from a borrowed turn.
#include "desktop_fixture.h"
static void held(int key,int mods){
    unsigned head=desk.head;
    desktop_key(key,mods);
    assert(!desktop_progress()&&desk.head==head&&desk.head!=desk.tail);
    assert(!desk.borrowed&&!desk.dispatching);
    desk.head=desk.tail;
}
static void key_matrix(void){
    // Exercise the real keyboard decoder, including modifier fall-through
    // from an open menu. All external calls assert in this fixture.
    for(int id=0;id<APPS;id++){
        nav_open(id);
        if(id==APP_NOTEPAD)copy_text(pad.path,PATH_CAP,HOME_PATH "/example.txt");
        for(int menu=0;menu<2;menu++){
            desk.menu=MENU_NONE;
            if(menu)menu_tab_open(id,0);
            __typeof__(desk) saved=desk;
            Popup saved_popup=active_popup;
            for(int mask=0;mask<16;mask++)for(int k=HID_A;k<=HID_MENU;k++){
                int mods=mask&1?MOD_CTRL:0;
                if(mask&2)mods|=MOD_SHIFT;
                if(mask&4)mods|=MOD_ALT;
                if(mask&8)mods|=MOD_GUI;
                desk=saved;active_popup=saved_popup;
                if(!local_key(k,mods))continue;
                desk.borrowed=1;
                key_event(k,mods);
                desk.borrowed=0;
            }
            desk=saved;active_popup=saved_popup;
        }
    }
    puts("PASS borrowed keyboard and menu routing across all windows and 16 modifier combinations");
}
int main(void){
    enum { W=800,H=450 };
    uint32_t *pixels=calloc(W*H,4),*arena=malloc(canvas_bytes());
    assert(pixels&&arena);
    screen=(Display){pixels,W,H,W,0};canvas_init(arena);
    desktop_start();places_start();desktop_draw();
    assert(panel_valid);
    assert(!desk.pending&&workspace_notice==&desk.media);
    desktop_keys_changed();assert(!desk.pending);
    desk.key_test=1;desktop_keys_changed();assert(desk.action&&desk.pending);
    desktop_tick();assert(!desk.pending&&!desk.key_test);
    // A blocked volume must keep its notice even if a frame finishes first.
    opened=1;*workspace_notice=1;desktop_media();desk.dirty=1;
    desktop_tick();assert(desk.pending&&desk.media&&!desk.dirty);
    opened=0;desktop_tick();assert(!desk.pending);
    desktop_key(HID_A,KEY_REPEAT);assert(desk.pending&&desk.action);
    desktop_tick();assert(!desk.pending);
    puts("PASS event-driven desktop, key reports, coalesced media and delayed workspace refresh");
    writes=0;
    assert(!desktop_progress()&&!writes);
    unsigned initial=desk.presents;
    for(unsigned i=0;i<30;i++){
        desktop_key(HID_A,KEY_REPEAT);
        desktop_tick();
    }
    assert(desk.presents==initial&&!writes);
    desk.dirty=1;desktop_key(HID_A,KEY_REPEAT);desktop_tick();
    assert(desk.presents==initial+1);
    puts("PASS ignored desktop repeats skip redraw and preserve existing damage");
    for(int x=113;x<116;x++)assert(!local_mouse((UiInput){.x=x,.y=task_y+8,.buttons=1}));
    opened=64;
    desktop_key(HID_LEFT_GUI,0);
    assert(!desktop_progress()&&desk.menu==MENU_START&&writes);
    desktop_key(HID_ESC,0);desktop_key(HID_F4,0);
    assert(!desktop_progress()&&foreground()==APP_MONITOR);
    writes=0;
    task_view.page=TM_PERFORMANCE;
    panel.points=HISTORY;panel.trace[0][HISTORY-1]=100;
    paint_charts=1;
    assert(!desktop_progress()&&writes&&!paint_charts);
    // A pending file request must not let later input overtake it.
    unsigned head=desk.head;
    desktop_key(HID_F2,0);desktop_key(HID_F3,0);
    assert(!desktop_progress()&&desk.head==head&&foreground()==APP_MONITOR&&opened==64);
    opened=0;desktop_tick();
    assert(desk.head==desk.tail&&!opened&&desk.windows[APP_FILES].visible&&foreground()==APP_CONSOLE);
    desktop_key(HID_F2,0);
    for(int j=0;j<INPUT_QUEUE-2;j++)desktop_key(HID_A,KEY_REPEAT);
    desk.buttons=1;desk.drag=DRAG_MOVE;
    queue_input((UiInput){0});
    assert(desk.drops==1&&desk.lost_pointer&&!desktop_progress()&&desk.queue[desk.head].key==HID_F2);
    head=desk.head;
    desktop_tick();
    assert(desk.action==ACTION_READY&&desk.head==(head+INPUT_BATCH)%INPUT_QUEUE&&desk.head!=desk.tail);
    for(unsigned i=INPUT_BATCH;i<INPUT_QUEUE;i+=INPUT_BATCH)desktop_tick();
    assert(!desk.action&&desk.head==desk.tail&&foreground()==APP_FILES&&!desk.buttons&&!desk.drag&&!desk.lost_pointer);
    puts("PASS parked desktop handles Start and chart paint, preserves FIFO order on saturation");
    desktop_key(HID_F7,0);
    for(int i=0;i<9;i++)desktop_key(HID_A,0);
    assert(desktop_progress()&&str_count(pad.text)==7);
    assert(!desktop_progress()&&str_count(pad.text)==9&&desk.head==desk.tail);
    held(HID_S,MOD_CTRL);held(HID_O,MOD_CTRL);
    assert(!pad.prompt);
    // In a compact work area Notepad can start against the right edge.
    Bounds b=desk.windows[APP_NOTEPAD].b;
    assert(b.x>=20&&b.y>=20);
    queue_input((UiInput){.x=b.x+30,.y=b.y+8,.buttons=1});
    queue_input((UiInput){.x=b.x+10,.y=b.y-12,.buttons=1});
    queue_input((UiInput){.x=b.x+10,.y=b.y-12});
    assert(!desktop_progress()&&!desk.drag&&desk.windows[APP_NOTEPAD].b.x==b.x-20&&
           desk.windows[APP_NOTEPAD].b.y==b.y-20);
    desk.dispatching=1;
    desktop_key(HID_RIGHT_GUI,0);
    assert(!desktop_progress()&&desk.menu==MENU_START);
    desktop_key(HID_ESC,0);desktop_key(HID_B,0);
    assert(!desktop_progress()&&!desk.menu&&str_count(pad.text)==9&&desk.head!=desk.tail);
    desk.dispatching=0;desktop_tick();
    assert(str_count(pad.text)==10);
    puts("PASS parked editing, bounded input batch, dragging and active UI owner exclusion");
    nav_open(GO_HOME);
    held(HID_UP,MOD_ALT);
    popup(MENU_BAR,0,0,APP_FILES);
    held(HID_R,MOD_CTRL);held(HID_UP,MOD_ALT|MOD_CTRL);
    desk.menu=0;
    int page=browser.page;
    browser.more=1;browser.sel=browser.count;
    desk.drag=DRAG_SIZE;desk.owner=APP_FILES;desk.buttons=1;
    b=desk.windows[APP_FILES].b;
    queue_input((UiInput){.x=b.x+b.w,.y=b.y+b.h,.buttons=1});
    queue_input((UiInput){.x=b.x+b.w,.y=b.y+b.h});
    queue_input((UiInput){.x=b.x+14,.y=b.y+10,.wheel=-1});
    assert(!desktop_progress()&&browser.page==page&&!desk.drag&&desk.head==desk.tail);
    held(HID_CAPS_LOCK,0);
    nav_open(APP_CONSOLE);
    held(HID_ENTER,0);held(HID_KP_ENTER,0);
    nav_open(GO_SETTINGS+SEC_WIFI);
    held(HID_R,0);held(HID_ENTER,0);held(HID_ESC,0);
    assert(!scan_requests);
    select_section(SEC_SOUND);
    sound.listening=1;
    held(HID_W,MOD_CTRL);held(HID_F4,MOD_ALT);
    sound.listening=0;
    desk.drag=DRAG_LEVEL;
    assert(!local_mouse((UiInput){.buttons=0}));
    desk.drag=DRAG_NONE;
    power_prompt(POWER_RESTART);power_dialog.apply=1;
    held(HID_SPACE,0);held(HID_ENTER,0);
    assert(!power_calls&&!desk.errors&&panel_valid);
    puts("PASS borrowed input defers device operations, console execution and power confirmation");
    power_prompt(POWER_NONE);
    key_matrix();
    free(arena);free(pixels);
}
