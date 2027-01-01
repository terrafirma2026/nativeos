#include "desktop_fixture.h"
static void report(BootKeyboard *kb,unsigned mods,unsigned key){
    const unsigned char data[8]={mods,0,key};
    keyboard_report(kb,data,tick,1000);desktop_tick();
}
#ifdef PREVIEW
#include <png.h>
static void snap(const char *name){
    char path[240];snprintf(path,sizeof path,"build/desktop/%s.png",name);
    png_image img={.version=PNG_IMAGE_VERSION,.width=screen.width,.height=screen.height,.format=PNG_FORMAT_BGR};
    unsigned char *data=malloc(screen.width*screen.height*3);
    for(unsigned i=0;i<screen.width*screen.height;i++)memcpy(data+i*3,screen.pixels+i,3);
    assert(png_image_write_to_file(&img,path,0,data,0,NULL));free(data);
}
#else
#define snap(s) ((void)0)
#endif
static void key(int k,int mods){desktop_key(k,mods);desktop_tick();assert(panel_valid);}
static void pointer(int x,int y,int buttons){
    panel.pointer=1;panel.buttons=buttons;panel.mx=x*desktop_view.w/1600;panel.my=y*desktop_view.h/900;
    desktop_mouse(panel.mx,panel.my,buttons,0);desktop_tick();assert(panel_valid);
}
static void keyboard_checks(void){
    BootKeyboard kb={0};
    // Verify every standard usage, including the navigation and keypad
    // clusters, without dispatching function keys or file actions.
    for(unsigned k=4;k<=103;k++){
        const unsigned char down[8]={0,0,k},up[8]={0};
        assert(keyboard_report(&kb,down,tick,1000)==1);
        assert(keyboard_report(&kb,down,tick,1000)==0);
        assert(keyboard_report(&kb,up,tick,1000)==0);
        assert(desk.queue[desk.head].key==(int)k);
        desk.head=desk.tail;
    }
    for(unsigned bit=1;bit<=128;bit*=2){
        assert(keyboard_report(&kb,(unsigned char[8]){bit,0,4},tick,1000)==1);
        assert(desk.queue[desk.head].mods==(int)bit);
        assert(!keyboard_report(&kb,(unsigned char[8]){0},tick,1000));
        desk.head=desk.tail;
    }
    assert(keyboard_report(&kb,(unsigned char[8]){0,0,4,5,6,7,8,9},tick,1000)==6);
    assert(!keyboard_report(&kb,(unsigned char[8]){0,0,1,1,1,1,1,1},tick,1000));
    assert(!keyboard_report(&kb,(unsigned char[8]){0,0,9,8,7,6,5,4},tick,1000));
    desk.head=desk.tail;
    report(&kb,0,0);
    key(60,0);
    report(&kb,0,4);keyboard_tick(&kb,tick+399,1000);desktop_tick();
    assert(same_text(term.input,"a"));
    keyboard_tick(&kb,tick+400,1000);desktop_tick();report(&kb,0,0);
    keyboard_tick(&kb,tick+900,1000);desktop_tick();assert(same_text(term.input,"aa"));
    key(4,1);key(57,0);assert(leds==3);key(5,0);key(5,32);key(57,0);
    assert(same_text(term.input,"Bb"));
    key(74,0);key(79,0);key(89,0);key(99,0);key(98,0);key(87,0);
    assert(same_text(term.input,"B1.0+b"));
    key(83,0);assert(leds==0);key(95,0);key(99,0);key(89,0);key(42,0);
    assert(same_text(term.input,"1.0+"));key(83,0);
    key(74,0);key(79,2);key(6,16);key(77,0);key(25,1);
    assert(same_text(term.input,"1.0+1"));key(4,1);key(27,16);assert(!term.input[0]);
    key(71,0);assert(leds==5);key(71,0);assert(leds==1);
    key(11,0);key(8,0);key(43,0);assert(same_text(term.input,"help"));
    key(41,0);key(41,0);key(68,0);assert(desk.key_test);key(59,0);
    assert(foreground()==APP_SETTINGS&&desk.section==5);key(68,0);key(41,0);
    assert(foreground()==-1);
    printf("PASS standard HID usages 4..103, eight modifiers, rollover, repeat, locks, numpad, text editing and F11\n");
}
static void click(int x,int y){pointer(x,y,1);pointer(x,y,0);}
static void scroll_checks(void){
    key(HID_F6,0);
    Window *w=&desk.windows[APP_SETTINGS];
    Bounds b=w->b,side=side_rect(b,SEC_ABOUT,SIDE_STEP);
    click(side.x+20,side.y+12);
    assert(desk.section==SEC_ABOUT&&!about.next&&!about.offset);
    Scroll s=app_scroll(APP_SETTINGS);
    assert(s.limit>0&&s.top==0&&s.thumb>0);
    assert(about.line[about.count-1].block==ABOUT_BLOCKS-1);
    snap("About");
    key(HID_PAGE_DOWN,0);assert(about.offset==s.rows);
    key(HID_END,0);assert(about.offset==s.limit);
    snap("About-end");
    key(HID_HOME,0);assert(!about.offset);
    key(HID_SPACE,0);key(HID_SPACE,KEY_REPEAT);assert(about.next);
    tick+=2700;desktop_tick();assert(about.offset==1);
    int x=s.track.x+9;
    desktop_mouse(x*desktop_view.w/1600,(s.track.y+6)*desktop_view.h/900,0,-1);
    desktop_tick();assert(about.offset==4&&!about.next);
    click(x,s.track.y+s.track.h-5);
    assert(about.offset==s.rows+4);
    s=app_scroll(APP_SETTINGS);
    pointer(x,scroll_thumb(s)+4,1);assert(desk.drag==DRAG_SCROLL);
    pointer(x,s.track.y+s.track.h+8,1);pointer(x,s.track.y+s.track.h+8,0);
    assert(about.offset==s.limit&&!desk.drag);
    Bounds play=button_rect(b,about_play);
    click(play.x+6,play.y+8);assert(about.next&&!about.offset);
    for(int i=0;i<170&&about.next;i++){tick+=2700;desktop_tick();assert(panel_valid);}
    assert(!about.next&&about.offset==s.limit);
    key(HID_HOME,0);key(HID_TAB,MOD_SHIFT);assert(desk.section==SEC_DEVICES);
    key(HID_TAB,0);key(HID_DOWN,0);assert(about.offset==1);
    key(HID_LEFT,MOD_ALT);assert(desk.section==SEC_DEVICES);
    key(HID_RIGHT,MOD_ALT);assert(desk.section==SEC_ABOUT&&about.offset==1);
    key(HID_F10,0);snap("About-full");key(HID_F10,0);
    w->b.w=WIN_MIN_W;w->b.h=WIN_MIN_H;key(HID_HOME,0);snap("About-small");
    assert(about.line[about.count-1].block==ABOUT_BLOCKS-1);
    w->b=b;key(HID_SPACE,0);key(HID_F9,0);assert(!about.next);
    key(HID_F6,0);key(HID_ESC,0);
    puts("PASS About reflow, wheel, page clicks, thumb capture, auto-scroll, navigation and pause");
}
int main(int argc,char **argv){
    unsigned w=1920,h=1080;
    size_t bytes=w*h*4;
    uint32_t *base=calloc(1,bytes),*pixels=calloc(1,bytes),*copy=malloc(bytes),*arena=malloc(canvas_bytes());
    assert(base&&pixels&&copy&&arena);
    if(argc>=3&&!strcmp(argv[1],"--wallpaper")){
        FILE *f=fopen(argv[2],"rb");assert(f);
        assert(fread(base,1,bytes,f)==bytes&&fgetc(f)==EOF);fclose(f);
    }
    screen=(Display){pixels,w,h,w,0};canvas_init(arena);canvas_background(base);
    panel=(Panel){.phase=NET_ONLINE,.ssh=1,.ip=0xc0a801df,.mbps=1000,.mhz=2800,.temperature=42,
        .total={21462253568ULL,268419072,476452ULL<<20},.available={21462056960ULL,187248128,461829ULL<<20},
        .ram_free=4122326,.points=HISTORY,.drive={0,0,1},.state={0,0,3}};
    for(int i=0;i<HISTORY;i++){
        panel.ram[i]=4632+(i>24?8:0)+(i>=39&&i<48?6:0);
        panel.trace[0][i]=4+i%7+(i%13==0?36:0);
        panel.trace[1][i]=(i>8&&i<20)||(i>35&&i<48)?100:0;
        panel.trace[2][i]=i>23&&i<43?64:0;
        panel.trace[3][i]=i>45&&i<56?100:0;
    }
    desktop_start();places_start();desktop_draw();assert(panel_valid);
    keyboard_checks();desktop_draw();
    memcpy(copy,pixels,bytes);snap("Desktop");
    writes=0;desktop_draw();assert(!writes);
    BootKeyboard kb={0};
    report(&kb,8,0);report(&kb,8,0);assert(!desk.menu);
    report(&kb,0,0);report(&kb,0,0);assert(desk.menu==MENU_START);
    report(&kb,128,0);report(&kb,0,0);assert(!desk.menu);
    report(&kb,8,0);report(&kb,10,0);report(&kb,8,0);report(&kb,0,0);assert(!desk.menu);
    report(&kb,8,0);report(&kb,0,0);key(40,0);assert(foreground()==APP_FILES);
    report(&kb,8,0);report(&kb,8,7);report(&kb,8,0);report(&kb,0,0);
    assert(!desk.menu&&foreground()==-1);
    report(&kb,128,7);report(&kb,0,0);assert(!desk.menu&&foreground()==APP_FILES);
    printf("PASS left/right GUI taps, held and repeated reports, mixed modifiers, Win+D and launcher Enter\n");
    assert(same_text(file_path(),HOME_PATH));snap("Files");
    key(HID_F8,0);assert(computer()&&browser.count==3);snap("Computer");
    key(40,0);key(81,0);key(81,0);key(81,0);key(40,0);assert(browser.mode==FILE_VIEW);
    key(41,0);key(63,0);assert(!desktop_charts());snap("Settings");
    key(40,0);assert(foreground()==APP_MONITOR&&desktop_charts());key(41,0);
    key(81,0);snap("Display");key(41,0);
    key(61,0);popup(MENU_START,7,task_y,0);desktop_draw();snap("Workspace");
    key(41,0);key(69,0);assert(!desktop_charts());
    assert(!memcmp(copy,pixels,w*(task_y*desktop_view.h/900)*4));
    key(69,0);key(41,0);key(41,0);assert(!memcmp(copy,pixels,bytes));
    click(48,39);assert(foreground()==APP_FILES);
    // Drag, resize, minimise, restore and maximise through actual HID paths.
    Window *f=desk.windows+APP_FILES;
    Bounds start=f->b;
    queue_input((UiInput){0,0,start.x+82,start.y+15,1,0});
    queue_input((UiInput){0,0,start.x+110,start.y+35,1,0});
    pointer(start.x+110,start.y+35,0);assert(abs(f->b.x-start.x-28)<=1&&abs(f->b.y-start.y-20)<=1);
    int rx=f->b.x+f->b.w-4,ry=f->b.y+f->b.h-4;
    pointer(rx,ry,1);pointer(rx+17,ry+20,1);pointer(rx+17,ry+20,0);
    assert(abs(f->b.w-start.w-17)<=1&&abs(f->b.h-start.h-20)<=1);
    key(66,0);assert(foreground()==-1);click(138,task_y+17);assert(foreground()==APP_FILES);
    key(67,0);assert(f->full);key(67,0);assert(!f->full);
    file_go("/");key(40,0);assert(same_text(file_path(),"/workspace"));
    key(80,0);assert(same_text(file_path(),"/"));key(79,0);assert(same_text(file_path(),"/workspace"));
    key(17,1);key(27,0);key(40,0);assert(same_text(browser.status,"Change saved"));
    key(76,0);assert(browser.mode==FILE_REMOVE);key(41,0);assert(browser.mode==FILE_LIST);
    file_go("/efi");key(17,1);assert(browser.mode==FILE_LIST);
    opened=1;file_list();assert(browser.count==0&&opened==1);opened=0;
    media++;desktop_media();desktop_tick();assert(same_text(file_path(),"/efi"));
    key(60,0);key(11,0);key(8,0);key(15,0);key(19,0);key(40,0);
    assert(same_text(term.previous,"help"));snap("Console");
    key(61,0);key(62,0);key(63,0);assert(foreground()==APP_SETTINGS);
    for(int i=0;i<SECTIONS;i++){assert(desk.section==i);key(HID_TAB,0);}
    key(81,0);key(22,0);assert(desk.solid);key(4,0);assert(!desk.solid);
    key(63,0);key(43,4);assert(foreground()!=APP_SETTINGS);
    key(61,4);assert(!desk.windows[APP_MONITOR].visible);
    key(69,0);pointer(450,450,2);pointer(450,450,0);
    assert(desk.menu==MENU_DESK);key(40,0);assert(desk.section==1);
    key(41,0);key(41,1);assert(desk.menu==MENU_START);key(41,0);
    key(HID_F7,0);assert(foreground()==APP_NOTEPAD);
    key(HID_A,0);key(HID_ENTER,0);key(HID_B,MOD_SHIFT);
    assert(same_text(pad.text,"a\nB")&&pad.dirty);
    key(HID_W,MOD_CTRL);assert(pad.prompt==NOTE_DISCARD);
    key(HID_ESC,0);key(HID_S,MOD_CTRL);assert(pad.prompt==NOTE_SAVE);
    key(HID_ESC,0);note_reset();
    copy_text(pad.text,sizeof pad.text,"#include <stdio.h>\n\nint main(void)\n{\n    puts(\"Hello from Native!\");\n    return 0;\n}\n");
    copy_text(pad.path,PATH_CAP,HOME_PATH "/Documents/hello.c");
    edit_reset(&pad.caret,pad.text,0);
    for(int i=0;i<APPS;i++)if(i!=APP_NOTEPAD)win_action(i,WIN_CLOSE);
    desktop_draw();snap("Notepad");
    char caption[80];assert(same_text(app_title(APP_NOTEPAD,caption),"hello.c - Notepad"));
    key(HID_F,MOD_ALT);assert(desk.menu==MENU_BAR&&desk.tab==0&&menu_items()==5);
    snap("File-menu");
    key(HID_RIGHT,0);assert(desk.tab==1);key(HID_END,0);key(HID_ENTER,0);
    assert(pad.caret.anchor==0&&pad.caret.pos==str_count(pad.text));
    key(HID_V,MOD_ALT);key(HID_ENTER,0);assert(note_size==20);key(HID_0,MOD_CTRL);assert(note_size==18);
    key(HID_H,MOD_ALT);key(HID_ENTER,0);assert(pad.prompt==NOTE_HELP);key(HID_ESC,0);
    Bounds tab=menu_tab(&note_menus,desk.windows[APP_NOTEPAD].b,0);
    click(tab.x+9,tab.y+7);assert(desk.menu==MENU_BAR);
    tab=menu_tab(&note_menus,desk.windows[APP_NOTEPAD].b,1);
    pointer(tab.x+14,tab.y+14,0);assert(desk.tab==1);
    click(desk.menu_x+50,desk.menu_y+57);assert(!desk.menu&&same_text(clipboard,pad.text));
    key(HID_F,MOD_ALT);key(HID_LEFT,0);assert(desk.tab==note_menus.count-1);key(HID_ESC,0);
    assert(!desk.menu&&foreground()==APP_NOTEPAD&&app_menus(APP_FILES));
    for(int i=0;i<APPS;i++){
        nav_open(i);key(HID_F,MOD_ALT);
        assert(desk.menu==MENU_BAR&&desk.owner==i&&desk.tab==0);
        key(HID_RIGHT,0);assert(desk.tab==1);
        key(HID_ESC,0);assert(!desk.menu&&foreground()==i);
    }
    nav_request(7);assert(computer()&&foreground()==APP_FILES);
    nav_request(1);assert(same_text(file_path(),HOME_PATH));
    file_go(DESKTOP_PATH);win_action(APP_FILES,WIN_MINIMIZE);nav_open(APP_FILES);
    assert(same_text(file_path(),DESKTOP_PATH));
    nav_request(8);assert(foreground()==APP_NOTEPAD);
    puts("PASS shared menu bar, window caption, Alt mnemonics, keyboard traversal, pointer switching and commands");
    note_reset();
    for(int i=0;i<APPS;i++)nav_open(i);
    // Include the maximum public text surface of an independent app.
    memset(sandbox_view.title,'W',sizeof sandbox_view.title-1);
    for(unsigned i=0;i<NAPP_ROWS;i++)memset(sandbox_view.line[i],'i',NAPP_TEXT);
    sandbox_view.maximum=sandbox_view.level=UINT32_MAX;
    folder.count=DESK_FILES;
    for(int k=0;k<DESK_FILES;k++){
        folder.items[k].dir=1;
        strcpy(folder.items[k].name,"this-is-a-long-filename");
    }
    for(int row=0;row<32;row++){
        memset(pad.text+row*97,'i',96);
        pad.text[row*97+96]='\n';
    }
    pad.text[32*97]=0;
    select_section(0);
    // Simultaneous maximal visible lines, long names and all five plots.
    for(int i=0;i<96;i++)terminal_line("abcdefghijklmnopqrstuvwxyz1234567890abcdefghijklmnopqrstuvwxyz1234567890");
    browser.count=16;browser.mode=FILE_LIST;
    for(int i=0;i<16;i++)memset(browser.items[i].name,'i',255),browser.items[i].name[255]=0;
    for(int i=0;i<APPS;i++)desk.windows[i].b=(Bounds){1,1,desktop_width-2,task_y-3};
    memset(file_path(),'i',PATH_CAP-1);file_path()[PATH_CAP-1]=0;
    memset(term.input,'i',73);term.input[73]=0;
    panel.points=61;popup(MENU_START,7,task_y,0);desktop_draw();assert(panel_valid);
    for(int i=0;i<FILE_LINES;i++)memset(browser.preview[i],'i',72),browser.preview[i][72]=0;
    browser.lines=FILE_LINES;browser.mode=FILE_VIEW;desktop_draw();assert(panel_valid);
    select_section(SEC_ABOUT);desktop_draw();
    for(int i=0;i<TM_PAGES;i++){
        task_view.page=i;desktop_draw();
        printf("Task page %d, %u commands\n",i,recording->used);
        assert(panel_valid);
    }
    task_view.page=TM_PERFORMANCE;desktop_draw();
    printf("About stress %u commands, %u rows, %u visible\n",recording->used,about.count,app_scroll(APP_SETTINGS).rows);
    assert(panel_valid);
    for(int at=0;at<=app_scroll(APP_SETTINGS).limit;at++){
        about.offset=at;desktop_draw();assert(panel_valid);
    }
    printf("Stress frame %u commands, %u layers\n",recording->used,recording->nlayers);
    // Device tree, all five traces and overlapping dialogs must still
    // leave room for a platform status message on top of the scene.
    select_section(SEC_DEVICES);pad.prompt=NOTE_HELP;
    power_prompt(POWER_OFF);desktop_draw();
    assert(panel_valid&&recording->nplots==5&&recording->nlayers<MAX_LAYERS);
    note("Restarting");assert(panel_valid);
    power_prompt(POWER_NONE);pad.prompt=0;
    folder.count=0;desk.menu=0;desk.last_click=0;
    for(int i=0;i<APPS;i++){win_action(i,WIN_CLOSE);desk.windows[i].b=apps[i].initial;}
    scroll_checks();
    // Reject an oversized frame without modifying the visible image.
    writes=0;begin_frame();
    for(unsigned i=0;i<=MAX_OPS;i++)box(0,0,12,12,FG);
    assert(!present_frame(0,raster_span)&&!writes);
    assert(!desk.errors);printf("PASS shared app windows, desktop restoration and file preview. Canvas %zu B\n",sizeof(Canvas));
    free(arena);free(base);free(copy);free(pixels);
}
