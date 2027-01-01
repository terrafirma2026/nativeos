// Force either an interrupt or a due timer at every body checkpoint.
// Both passes must issue exactly the same list as continuous recording.
static unsigned interrupts,timer_only;
#define DISPLAY_WAKE() (timer_only?0:++interrupts)
#define DISPLAY_DUE() timer_only
#include "desktop_fixture.h"

static void check_body(int app,unsigned min_pauses){
    Bounds b=desk.windows[app].b;
    int offset=pad.offset;
    SceneList *expected=malloc(sizeof *expected);assert(expected);
    viewport=desktop_view;
    begin_frame();
    live_frames=body_row=0;
    assert(apps[app].body(b)&&!recording->failed&&recording->used);
    *expected=*recording;
    live_frames=1;
    for(int mode=0;mode<2;mode++){
        timer_only=mode;body_row=0;
        if(app==APP_NOTEPAD)pad.offset=offset;
        begin_frame();
        unsigned pauses=0;
        do{
            frame_work.cursor.wake=DISPLAY_WAKE();
            if(apps[app].body(b))break;
            assert(body_row>0&&++pauses<128);
        }while(1);
        assert(pauses>=min_pauses&&!recording->failed);
        assert(recording->used==expected->used&&recording->nlayers==expected->nlayers);
        assert(recording->nplots==expected->nplots);
        for(unsigned i=0;i<expected->nlayers;i++)assert(layer_matches(expected,recording,i));
    }
    timer_only=live_frames=body_row=0;
    free(expected);
}

int main(void){
    screen=(Display){NULL,1920,1080,1920,0};
    uint32_t *ram=calloc(1,canvas_bytes());assert(ram);
    canvas_init(ram);desktop_start();fixture_machine();
    panel.points=HISTORY;panel.ram[0]=1000;
    check_body(APP_ELAPSED,1);check_body(APP_ELAPSED2,1);check_body(APP_STORE,3);
    check_body(APP_SANDBOX,4);
    nav_open(APP_MONITOR);
    for(int i=0;i<TM_PAGES;i++){
        task_view.page=i;
        check_body(APP_MONITOR,4);
    }
    task_view.page=TM_PERFORMANCE;
    check_body(APP_MONITOR,5);
    for(int i=0;i<100;i++)terminal_line("Console history");
    check_body(APP_CONSOLE,10);
    nav_open(GO_COMPUTER);check_body(APP_FILES,2);
    nav_open(GO_HOME);check_body(APP_FILES,3);
    browser.mode=FILE_VIEW;browser.lines=10;
    for(int i=0;i<browser.lines;i++)strcpy(browser.preview[i],"File preview");
    check_body(APP_FILES,5);
    nav_open(GO_SETTINGS+SEC_DEVICES);check_body(APP_SETTINGS,4);
    select_section(SEC_ABOUT);check_body(APP_SETTINGS,4);
    select_section(SEC_STORAGE);check_body(APP_SETTINGS,2);
    select_section(SEC_USB);check_body(APP_SETTINGS,3);
    sound_add(0,"Speakers",NULL,0);sound_add(1,"Microphone",NULL,0);
    select_section(SEC_SOUND);check_body(APP_SETTINGS,2);
    select_section(SEC_WIFI);wlan.count=3;check_body(APP_SETTINGS,3);
    nav_open(APP_NOTEPAD);
    for(int i=0;i<NOTE_CAP;i++)pad.text[i]=i%23==22?'\n':'a'+i%23;
    pad.caret.pos=NOTE_CAP;pad.caret.anchor=NOTE_CAP-42;
    pad.offset=NOTE_CAP; // Clamp to the last page, then resume across ring wrap.
    check_body(APP_NOTEPAD,NOTE_CAP/256+10);
    memset(pad.text,'x',NOTE_CAP);pad.prompt=NOTE_HELP;pad.offset=0;
    check_body(APP_NOTEPAD,NOTE_CAP/256);
    free(ram);
    puts("PASS interrupted and deadline-sliced app bodies preserve every layer and plot");
}
