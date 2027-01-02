// Exercise the local Console, workspace adapter, renderer and real timer
// queue. All file operations are against a controlled in-memory document.
#include <stdint.h>
typedef uint32_t UINT32;
typedef uint64_t UINT64;
#include "core/timers/tsc.h"
static uint64_t now;
static uint64_t ordered_time(void){return now;}
static void timer_rearm(void){}
#include "core/timers/timer.h"
#define DOCUMENT_TEST
static unsigned pause_now;
#define DISPLAY_WAKE() pause_now
#define DISPLAY_DUE() 0
#define NATIVE_X64_HOST 1
#include "network/host.h"
NetworkHost net_host;
#include "apps/x64/image.h"
static const char *nx_reason;
static char nx_output[NX_OUTPUT_SIZE];
static uint64_t pages_get(unsigned,int);
static int pages_put(uint64_t);
static int native_x64_run(const unsigned char *,unsigned,unsigned,int *);
#include "desktop_fixture.h"
#include "apps/x64/view.h"

static uint8_t file[NX64_CAP];
static unsigned size,reads,changed,short_read,revision,directory,close_error;
unsigned ws_revision(unsigned i){return i?0:revision;}
int ws_idle(void){return !opened;}
int volume_space(unsigned i,uint64_t *total,uint64_t *space){
    (void)i;*total=*space=0;return 0;
}
int ws_stat(const char *path,unsigned h,unsigned *a){
    assert(!desk.borrowed&&!path&&h&&h==opened);
    a[0]=size;a[1]=directory?0040755:0100644;a[2]=0;return 0;
}
int ws_open(const char *path,unsigned flags,unsigned *h){
    assert(!opened&&flags==1&&under_path(path,HOME_PATH));
    if(strcmp(path,"/workspace/score.napp")&&strcmp(path,"/workspace/Demo.txt")&&
       strcmp(path,"/workspace/Local app.nx64"))return 2;
    opened=*h=1;return 0;
}
int ws_io(unsigned h,int write,uint64_t pos,uint8_t *b,unsigned n,unsigned *done){
    assert(h==opened&&opened&&!write&&!pos&&n>=size);
    memcpy(b,file,size);*done=size-short_read;reads++;revision+=changed;return 0;
}
int ws_close(unsigned h){assert(h&&h==opened);opened=0;return close_error;}
int ws_change(unsigned op,const char *s,const char *t){(void)op;(void)s;(void)t;abort();}
int ws_next(unsigned h,char *name,unsigned *a){(void)h;(void)name;(void)a;abort();}

static void command(const char *s){
    nav_open(APP_CONSOLE);
    assert(strlen(s)<sizeof term.input);
    strcpy(term.input,s);terminal_run();assert(!opened);
}
// The VM tests exercise the CPU transition. Here a fake entry checks that
// both UI routes submit the exact private image with storage released.
static uint8_t *loaded;
static unsigned calls,no_pages,failed;
static uint64_t pages_get(unsigned count,int dma){
    assert(!loaded&&!dma&&count==17);
    if(no_pages)return 0;
    loaded=malloc(count*4096);assert(loaded);return (uintptr_t)loaded;
}
static int pages_put(uint64_t base){
    assert(loaded&&(uintptr_t)loaded==base);free(loaded);loaded=NULL;return 1;
}
static int native_x64_run(const uint8_t *code,unsigned n,unsigned entry_offset,int *result){
    assert(!opened&&loaded&&code==loaded+8&&size==n+8&&entry_offset==8&&!memcmp(code,file+8,n));
    calls++;
    if(failed){nx_reason="Program fault.";return 0;}
    strcpy(nx_output,"Local");*result=INT32_MIN;return 1;
}
static const char *last_line(void){return term.lines[(term.written-1)%96];}
static unsigned driver_calls,driver_slot;
static const char *module_load(unsigned slot,const uint8_t *code,unsigned length,unsigned entry){
    assert(!opened&&loaded&&code==loaded+NX64_HEADER&&size==length+NX64_HEADER&&entry==8);
    assert(!memcmp(code,file+NX64_HEADER,length));
    driver_slot=slot;driver_calls++;return slot?"Replacement":"Loaded";
}
static const char *module_run(unsigned slot){driver_slot=slot;driver_calls++;return "Requested";}
static const char *module_unload(unsigned slot){driver_slot=slot;driver_calls++;return "Stopped";}
static const char *driver_install(const uint8_t *data,unsigned n,unsigned entry){
    assert(data==loaded&&n==size&&entry==8);return "Installed";
}
static const char *driver_uninstall(unsigned id){assert(id==3);return "Uninstalled";}
static void driver_list(void){driver_calls++;terminal_line("Slot list");}
// Exercise the real window lifecycle with a stand-in for the NX64 entry.
typedef struct { uint8_t *data; } NxSpace;
static unsigned releases,callbacks;
static void nx_release(NxSpace *s){s->data=NULL;}
static void release_sockets(void){releases++;}
static int nx_call(NxSpace *s,unsigned entry){
    NativeWindow *m=(NativeWindow *)(s->data+NX_MAIL_OFFSET);
    assert(entry==7&&m->event==NW_NETWORK&&((NetMailbox *)(m+1))->api==net_host.api);
    m->magic=NX_MAIL_WINDOW;
    if(++callbacks==2)strcpy(m->line[0],"Ready");
    return 0;
}
#include "apps/x64/local.h"
static void check_network_window(void){
    static _Alignas(16) uint8_t data[NX_MAX];
    static const NativeNetwork api={0};
    NxSpace s={data};
    NativeWindow *m=nx_mail(&s);
    *m=(NativeWindow){.magic=NX_MAIL_WINDOW,.title="TCP",.after_ms=500};
    nx_network(m)->requested=1;
    net_host=(NetworkHost){.api=&api,.release=release_sockets};
    assert(nx_local_open(&s,7)&&sandbox_ready()&&sandbox.armed);
    uint64_t due=sandbox.alarm.due;
    sandbox.changed=desk.dirty=0;
    sandbox_dispatch();
    assert(callbacks==1&&!sandbox_ready()&&!sandbox.changed&&!desk.dirty);
    net_host.pending=1;sandbox_dispatch();
    assert(callbacks==2&&sandbox.changed&&desk.dirty&&sandbox.armed&&sandbox.alarm.due==due);
    net_host.pending=1;sandbox_stop();
    assert(releases==1&&!sandbox_ready()&&!timers.head&&!net_host.subscribed);
    puts("PASS network events preserve the timer, skip unchanged frames and release on close");
}
static void nx_fixture(unsigned n){
    assert(n>=18&&n<=NX64_CAP);
    memcpy(file,"NX64\x08\x00\x00\x80NXR1",12);
    unsigned last=n-NX64_HEADER-1;
    file[12]=last;file[13]=last>>8;file[14]=file[15]=0;
    size=n;
}
static void check_drivers(void){
    unsigned initial=reads,apps=calls;
    const char *load="driver load /workspace/Local app.nx64";
    const char *bad[]={"driver unload","driver run 0","driver run 129","driver run 01",
        "driver unload 3x","driver replace 8","driver run 4294967297",
        "driver replace 0 /workspace/Local app.nx64","driver load /workspace/../a.nx64",
        "driver load /efi/Local app.nx64","driver load /workspace/Local app.c"};
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++)command(bad[i]);
    assert(!driver_calls&&reads==initial&&!loaded);
    size=10;memcpy(file,"NX64\1\0\0\0\0\0",10);
    command(load);assert(!driver_calls&&!loaded);
    nx_fixture(18);
    file[0]=0;command(load);file[0]='N';
    assert(!strcmp(last_line(),"Wrong architecture or invalid image."));
    changed=1;command(load);changed=0;
    assert(!driver_calls&&!loaded);
    command(load);
    assert(!strcmp(last_line(),"Loaded")&&driver_calls==1&&!driver_slot&&!loaded);
    command("driver replace 128 /workspace/Local app.nx64");
    assert(!strcmp(last_line(),"Replacement")&&driver_slot==HW_PCI_LIMIT&&!loaded);
    command("driver run 10");assert(driver_slot==10&&!strcmp(last_line(),"Requested"));
    command("driver unload 1");assert(driver_slot==1&&!strcmp(last_line(),"Stopped"));
    command("driver list");assert(!strcmp(last_line(),"Slot list"));
    assert(driver_calls==5&&calls==apps);
    command("driver install /workspace/Local app.nx64");assert(!strcmp(last_line(),"Installed"));
    command("driver uninstall 3");assert(!strcmp(last_line(),"Uninstalled"));
    strcpy(term.input,"dri");terminal_key(HID_TAB,0);assert(!strcmp(term.input,"driver"));
#ifdef NATIVE_TINYCC
    note_reset();
    command("driver example edu");
    assert(foreground()==APP_NOTEPAD&&pad.dirty&&pad.source&&!strcmp(pad.text,tiny_driver_edu));
    command("driver example sata");assert(!strcmp(pad.text,tiny_driver_edu));
    note_reset();command("driver example sata");assert(!strcmp(pad.text,tiny_driver_sata));
    note_reset();command("driver example pci");assert(!strcmp(pad.text,tiny_driver_pci));
    note_reset();command("driver example pch");assert(!strcmp(pad.text,tiny_driver_pch));
    command("app c");assert(!strcmp(pad.text,tiny_driver_pch));
    note_reset();command("app c");assert(pad.dirty&&pad.source&&!strcmp(pad.text,tiny_window_demo));
    command("driver example pci");assert(!strcmp(pad.text,tiny_window_demo));
    note_reset();
#endif
    puts("PASS local driver snapshot, slot routing, replace, run, unload and workspace checks");
}
static void check_nx64(void){
    const char *run="app run /workspace/Local app.nx64";
    unsigned entry_offset,initial=reads;
    command("app example");sandbox_dispatch();assert(sandbox.armed);
    uint64_t alarm=sandbox.alarm.due;
    nx_fixture(18);
    for(unsigned n=0;n<18;n++)assert(!nx64_image(file,n,&entry_offset));
    assert(nx64_image(file,18,&entry_offset)&&entry_offset==8);
    nx_fixture(NX64_CAP);
    assert(!nx64_image(file,NX64_CAP+1,&entry_offset)&&nx64_image(file,NX64_CAP,&entry_offset));
    command("app run /efi/a.nx64");command("app run /workspace/../a.nx64");
    assert(!strcmp(last_line(),"Choose a " DRIVER_EXT " file under Home."));
    size=NX64_CAP+1;command(run);
    nx_fixture(18);directory=1;command(run);directory=0;
    no_pages=1;command(run);no_pages=0;
    assert(reads==initial&&!strcmp(last_line(),"Insufficient memory."));
    for(unsigned i=0;i<4;i++){file[i]^=1;command(run);file[i]^=1;}
    file[7]=0;command(run);file[7]=128;
    file[8]=0;command(run);file[8]='N';
    assert(!strcmp(last_line(),"Wrong architecture or invalid image."));
    changed=1;command(run);changed=0;
    short_read=1;command(run);short_read=0;
    close_error=1;command(run);close_error=0;
    assert(!loaded&&!calls);
    nx_fixture(NX64_CAP);command(run);
    assert(calls==1&&!loaded&&!strcmp(last_line(),"x86-64 returned -2147483648"));
    assert(!strcmp(term.lines[(term.written-2)%96],"Local"));
    nx_fixture(18);failed=1;command(run);failed=0;
    assert(calls==2&&!loaded&&!strcmp(last_line(),"Program fault."));
    // Simulate a selected row. Enter alone or repeated Enter cannot run it.
    desk.windows[APP_FILES].visible=1;nav_open(APP_FILES);
    browser.count=1;browser.sel=0;browser.revision=revision;browser.media=media;
    strcpy(file_path(),HOME_PATH);strcpy(browser.items[0].name,"Local app.nx64");
    key_event(HID_ENTER,0);assert(files_modal()&&browser.cancel);
    key_event(HID_ENTER,0);assert(!files_modal()&&calls==2);
    key_event(HID_ENTER,0);key_event(HID_TAB,0);key_event(HID_ENTER,KEY_REPEAT);
    assert(files_modal()&&!browser.cancel&&calls==2);
    key_event(HID_A,0);assert(!strcmp(browser.edit,run+8));
    revision++;key_event(HID_ENTER,0);
    assert(!files_modal()&&calls==2&&begins(browser.status,"Drive busy or changed."));
    browser.revision=revision;
    key_event(HID_ENTER,0);key_event(HID_TAB,0);key_event(HID_ENTER,0);
    assert(foreground()==APP_CONSOLE&&calls==3);
    nav_open(APP_FILES);file_command(ACT_OPEN);
    Bounds b=desk.windows[APP_FILES].b,run_button=button_rect(window_dialog(b),dialog_buttons[DIALOG_APPLY]);
    files_press(b,run_button.x+4,run_button.y+3);
    assert(foreground()==APP_CONSOLE&&!files_modal()&&calls==4&&!loaded&&!opened);
    assert(sandbox.active&&sandbox.armed&&sandbox.alarm.due==alarm&&timers.head==&sandbox.alarm);
    command("app stop");assert(!timers.head);
    puts("PASS NX64 validation, workspace revisions, Files confirmation and Console results");
}
static void check_parser(void){
    NappProgram p;NappState state={0};NappResult result;
    const char *bad[]={
        "NAPP 2","NAPP 1\ntitle X\nline 1 {8}\non open\nstop",
        "NAPP 1\ntitle X\nline 1 {\non open\nstop",
        "NAPP 1\ntitle X\nline 1 A\nline 1 B\non open\nstop",
        "NAPP 1\ntitle X\nline 1 A\non timer\nstop",
        "NAPP 1\ntitle X\nline 1 A\non open\nstop\non open\nstop"
    };
    for(unsigned i=0;i<sizeof bad/sizeof *bad;i++)
        assert(napp_parse(&p,(const uint8_t *)bad[i],strlen(bad[i])));
    const char *badop[]={"call 0","set r8 1","add r1 4294967296","copy r0 r9","mod r0 0",
        "after 0","after 49","after 3600001","after 100","ifzero r0 0","ifzero r1 1",
        "sub r0 -1","seconds r3 stray","stop extra","on bogus","jump 0",""};
    char src[512];
    for(unsigned i=0;i<sizeof badop/sizeof *badop;i++){
        snprintf(src,sizeof src,"NAPP 1\ntitle X\nline 1 v\non open\n%s",badop[i]);
        assert(napp_parse(&p,(const uint8_t *)src,strlen(src)));
    }
    strcpy(src,"NAPP 1\ntitle X\nline 1 v\non open\n");
    for(unsigned i=0;i<NAPP_BUDGET;i++)strcat(src,"add r0 1\n");
    assert(!napp_parse(&p,(const uint8_t *)src,strlen(src)));
    assert(!napp_event(&p,&state,NA_OPEN,0,&result)&&state.r[0]==NAPP_BUDGET);
    strcat(src,"add r0 1\n");
    assert(napp_parse(&p,(const uint8_t *)src,strlen(src)));
    assert(napp_parse(&p,file,NAPP_SOURCE+1)&&napp_parse(&p,file,0));
    static const uint8_t good[]="NAPP 1\r\ntitle Safe\nline 1 {0}\non open\nset r0 4294967295\n"
        "add r0 2\nmul r0 7\nmod r0 5\ncopy r1 r0\non right\nstop";
    assert(!napp_parse(&p,good,sizeof good-1));
    assert(!napp_event(&p,&state,NA_OPEN,0,&result)&&state.r[0]==2&&state.r[1]==2);
    assert(napp_event(&p,&state,NA_RIGHT,0,&result)==1);
    assert(napp_event(&p,&state,NA_EVENTS,0,&result)<0);
    p.block[NA_OPEN].count=NAPP_BUDGET+1;
    assert(napp_event(&p,&state,NA_OPEN,0,&result)<0);
    for(unsigned i=0;i<sizeof good-1;i++){
        memcpy(file,good,sizeof good);
        file[i]=0;
        assert(napp_parse(&p,file,sizeof good-1));
    }
    // A mutation may be another legal program. Every accepted variant
    // still has a bounded event span and a bounded text expansion.
    memcpy(file,sandbox_example,sizeof sandbox_example);
    for(unsigned i=0;i<sizeof sandbox_example-1;i++){
        uint8_t saved=file[i];
        for(unsigned byte=0;byte<256;byte++){
            file[i]=byte;
            if(napp_parse(&p,file,sizeof sandbox_example-1))continue;
            state=(NappState){0};
            for(unsigned e=0;e<NA_EVENTS;e++){
                assert(napp_event(&p,&state,e,UINT32_MAX,&result)>=0);
                assert(result==NA_KEEP_TIMER||result==NA_CANCEL_TIMER||
                       (result>=NAPP_MIN_MS&&result<=NAPP_MAX_MS));
            }
            for(unsigned j=0;j<NAPP_ROWS;j++){
                char text[NAPP_TEXT+1];
                napp_format(text,p.line[j],&state);assert(strlen(text)<=NAPP_TEXT);
            }
        }
        file[i]=saved;
    }
}
static void check_app(void){
    const char *dma[]={"dma","dma reads 0","dma reads 1","dma reads 2","dma reads 3",
        "dma desktop 0","dma desktop 1","dma desktop 2","dma desktop 3",
        "dma remote 0","dma remote 1","dma remote 2","dma remote 3"};
    for(unsigned i=0;i<sizeof dma/sizeof *dma;i++){
        command(dma[i]);
        char expected[30];snprintf(expected,sizeof expected,"Device report %u",55+i);
        assert(!strcmp(term.lines[(term.written-1)%96],expected));
    }
    command("dma reads 2 extra");
    assert(!strcmp(term.lines[(term.written-1)%96],"Unknown command. Type help."));

    command("app edit");assert(pad.dirty&&!pad.source&&!strcmp(pad.text,sandbox_example));
    strcpy(pad.text,"Keep this change");command("app edit");assert(!strcmp(pad.text,"Keep this change"));
    now=UINT64_MAX-hz+1;
    command("app example");
    assert(foreground()==APP_SANDBOX&&sandbox_ready()&&!timers.head);
    sandbox_dispatch();
    assert(sandbox.state.r[0]==60&&timers.head==&sandbox.alarm&&!sandbox.alarm.due);
    sandbox_snapshot();assert(!strcmp(sandbox_view.line[1],"60 s"));
    live_frames=1;body_row=0;begin_frame();pause_now++;
    assert(!draw_sandbox(apps[APP_SANDBOX].initial));
    now=0;assert(timer_dispatch(now)==TIMER_RAN&&sandbox.due&&!timers.head);
    sandbox_dispatch();
    assert(sandbox.state.r[0]==59&&!strcmp(sandbox_view.line[1],"60 s"));
    frame_work.cursor.wake=pause_now;
    assert(draw_sandbox(apps[APP_SANDBOX].initial)&&!recording->failed);live_frames=body_row=0;
    sandbox_snapshot();assert(!strcmp(sandbox_view.line[1],"59 s"));
    key_event(HID_SPACE,0);sandbox_dispatch();assert(!timers.head&&!sandbox.armed);
    key_event(HID_SPACE,0);sandbox_dispatch();assert(sandbox.armed);
    key_event(HID_ENTER,0);sandbox_dispatch();assert(sandbox.state.r[0]==60);
    command("app run /workspace/../score.napp");command("app run /efi/score.napp");
    command("app run /workspace/score.elf");assert(!reads);
    size=NAPP_SOURCE+1;command("app run /workspace/score.napp");assert(!reads);
    size=5;memcpy(file,"oops!",5);command("app run /workspace/score.napp");
    assert(reads==1&&sandbox.state.r[0]==60&&sandbox.armed);
    FILE *f=fopen("apps/examples/score.napp","rb");assert(f);
    size=fread(file,1,sizeof file,f);assert(feof(f)&&size&&size<=NAPP_SOURCE);fclose(f);
    changed=1;command("app run /workspace/score.napp");changed=0;
    short_read=1;command("app run /workspace/Demo.txt");short_read=0;
    assert(sandbox.state.r[0]==60&&sandbox.armed);
    now=sandbox.alarm.due;assert(timer_dispatch(now)==TIMER_RAN&&sandbox.due);
    command("app run /workspace/score.napp");
    assert(sandbox.opening&&!sandbox.due&&!sandbox.state.r[0]&&foreground()==APP_SANDBOX);
    memset(file,0,sizeof file);sandbox_dispatch();
    assert(!strcmp(sandbox.program.title,"Task counter"));
    key_event(HID_DOWN,0);sandbox_dispatch();assert(!sandbox.state.r[0]);
    for(unsigned i=0;i<SANDBOX_KEYS+3;i++)key_event(HID_UP,0);
    assert(sandbox.dropped==3&&sandbox.count==SANDBOX_KEYS);
    while(sandbox_ready())sandbox_dispatch();
    assert(sandbox.state.r[0]==SANDBOX_KEYS);
    now+=hz*4;
    assert(timer_dispatch(now)==TIMER_RAN);sandbox_dispatch();
    assert(sandbox.state.r[1]==4&&sandbox.armed);
    key_event(HID_F9,0);assert(!shown(APP_SANDBOX));
    command("app stop");assert(!sandbox.active&&!sandbox_ready()&&!timers.head);
    command("app example");sandbox_dispatch();key_event(HID_ESC,0);
    assert(!sandbox.active&&!sandbox_ready()&&!timers.head&&!sandbox.state.r[0]&&!desk.windows[APP_SANDBOX].visible);
}
static void check_native_view(void){
    NativeWindow m={.magic=NX_MAIL_WINDOW,.title="Test",.line={"OK"},.after_ms=50};
    assert(nx_valid_view(&m));
    m.after_ms=0;assert(nx_valid_view(&m));
    m.after_ms=49;assert(!nx_valid_view(&m));
    m.after_ms=3600001;assert(!nx_valid_view(&m));
    m.after_ms=3600000;assert(nx_valid_view(&m));
    m.title[0]=0;assert(!nx_valid_view(&m));
    memset(m.title,'A',sizeof m.title);assert(!nx_valid_view(&m));
    m.title[32]=0;
    memset(m.line[3],'x',sizeof m.line[3]);assert(!nx_valid_view(&m));
    m.line[3][64]=0;assert(nx_valid_view(&m));
    m.line[3][63]=31;assert(!nx_valid_view(&m));
    m.line[3][63]=0;m.magic=0;assert(!nx_valid_view(&m));
}
int main(void){
    check_native_view();
    hz=1000000;
    screen=(Display){NULL,1920,1080,1920,0};
    uint32_t *arena=calloc(1,canvas_bytes());assert(arena);
    canvas_init(arena);desktop_start();check_parser();check_app();check_nx64();check_drivers();check_network_window();
    command("model result");
    assert(!strcmp(term.lines[(term.written-1)%96],"model result"));
    free(arena);
    printf("PASS bounded NAPP text, workspace load and replacement, private state, timer wrap, paused paint, input queue and stop (%zu bytes)\n",sizeof sandbox+sizeof sandbox_view);
}
