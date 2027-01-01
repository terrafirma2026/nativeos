// Run both real app objects from private, sealed pages. The simulated
// catalogue can be changed while an old window is still receiving alarms.
#include <assert.h>
#include <string.h>
#include <sys/mman.h>
#define APP_PIN_TEST
#include "apps/elf.h"
typedef uint32_t UINT32;
typedef uint64_t UINT64;
#include "core/timers/tsc.h"
static uint64_t now;
static uint64_t ordered_time(void){return now;}
static void timer_rearm(void){}
#include "core/timers/timer.h"
#include "packages/list.h"
static unsigned installed[STORE_ROWS],available_versions[STORE_ROWS],bad,downloads;
#define STORE_ONLINE_REFRESH() (++downloads)
static const char *store_status="Offline";
static unsigned store_installed(unsigned i){return installed[i];}
static unsigned store_available(unsigned i){return available_versions[i];}
static uint8_t source[APP_PAGE];
static const unsigned char *store_payload(unsigned i,unsigned *n){
    if(i){
        static const uint8_t sample[]="int main(){return 2;}";
        *n=sizeof sample-1;return sample;
    }
    const uint8_t *p=elapsed_payload(installed[0],n);
    memcpy(source,p,*n);
    if(bad)source[64]^=1;
    return source;
}
static int store_action(unsigned i,unsigned op){
    if(op==1)installed[i]=available_versions[i];
    if(op==2)installed[i]=0;
    return 1;
}
static uint8_t *code;
static unsigned live_pages;
static uint8_t *elapsed_page(void){
    unsigned slot=live_pages&1;
    assert(!(live_pages&(1u<<slot)));
    live_pages|=1u<<slot;
    uint8_t *p=code+APP_PAGE*slot;
    assert(!mprotect(p,APP_PAGE,PROT_READ|PROT_WRITE));
    return p;
}
static void pages_put(uintptr_t page){
    unsigned slot=page==(uintptr_t)code?0:1;
    assert(page==(uintptr_t)(code+APP_PAGE*slot)&&(live_pages&(1u<<slot)));
    live_pages&=~(1u<<slot);
}
static unsigned irq;
#define DISPLAY_WAKE() irq
#define DISPLAY_DUE() 0
#include "desktop_fixture.h"

static void dispatch(void){
    assert(!mprotect(code,APP_PAGE*2,PROT_READ|PROT_EXEC));
    elapsed_dispatch();
}
static void object_tests(void){
    _Alignas(APP_PAGE) uint8_t page[APP_PAGE];
    AppImage image;
    assert(app_load(elapsed_release_v2,sizeof elapsed_release_v2,2,page,&image));
    for(unsigned v=1;v<=2;v++){
        unsigned n;
        const uint8_t *p=elapsed_payload(v,&n);
        AppImage expected;
        assert(n<=APP_PAGE&&app_parse(p,n,&expected));
        assert(!app_load(p,n,v^3,page,&image)&&!app_load(p,n,v,page+1,&image));
        assert(!app_load(p,n,0,page,&image)&&!app_load(p,n+1,v,page,&image));
        memcpy(source,p,n);
        memset(page,0x3c,APP_PAGE);
        for(unsigned i=0;i<n;i++){
            assert(!app_load(source,i,v,page,&image));
            source[i]^=1;
            assert(!app_load(source,n,v,page,&image));
            source[i]^=1;
        }
        for(unsigned i=0;i<APP_PAGE;i++)assert(page[i]==0x3c);
        assert(app_load(source,n,v,page,&image));
        assert(image.text==expected.text&&image.length==expected.length);
        assert(!memcmp(&image.info,&expected.info,sizeof image.info));
        assert(!memcmp(page,p+image.text,image.length));
        Elf64_Ehdr h;Elf64_Shdr s[9];
        memcpy(&h,p,sizeof h);memcpy(s,p+h.e_shoff,sizeof s);
        // Exercise bounds and permission checks separately from pinning.
#define REJECT(at,value) do { \
            __typeof__(at) x=(value); \
            memcpy(source+(size_t)((uint8_t *)&(at)-(uint8_t *)s)+h.e_shoff,&x,sizeof x); \
            assert(!app_parse(source,n,&image));memcpy(source,p,n); \
        } while(0)
        REJECT(s[1].sh_flags,7);REJECT(s[1].sh_addralign,3);REJECT(s[1].sh_offset,UINT64_MAX);
        REJECT(s[1].sh_size,UINT64_MAX);REJECT(s[2].sh_offset,64);
        REJECT(s[3].sh_type,4);REJECT(s[6].sh_link,2);REJECT(s[6].sh_entsize,1);
        REJECT(s[7].sh_offset,h.e_shoff+1);REJECT(s[8].sh_name,UINT32_MAX);
#undef REJECT
        static const unsigned positions[]={0,4,5,6,16,18,20,24,32,40,48,52,58,60,62};
        for(unsigned i=0;i<sizeof positions/sizeof *positions;i++){
            source[positions[i]]^=1;
            assert(!app_parse(source,n,&image));
            source[positions[i]]^=1;
        }
        for(unsigned j=0;j<sizeof(Elf64_Sym)*4;j++){
            source[s[6].sh_offset+j]^=1;
            assert(!app_parse(source,n,&image));
            source[s[6].sh_offset+j]^=1;
        }
        source[s[4].sh_offset+4]++;assert(!app_parse(source,n,&image));
    }
}
static void launch(int to){
    popup(MENU_START,7,task_y,0);
    for(int i=0;i<LAUNCHERS;i++)if(menu_entry(i)->command==to){
        desk.item=i;assert(!local_choice(i));menu_choose();return;
    }
    assert(0);
}
static void test_windows(void){
    now=UINT64_MAX-hz+1;
    launch(GO_ELAPSED);
    assert(foreground()==APP_ELAPSED&&elapsed.ready==1&&elapsed.live==1&&!elapsed.alarms);
    dispatch();
    NativeInstance id=elapsed.slot[0].id;
    assert(id&&!strcmp(elapsed.label[0].text,"0 s")&&!elapsed.slot[0].alarm.due);
    assert(elapsed_wake(id,5)==N_STALE&&elapsed_text(id,"stale",5)==N_STALE);
    win_action(APP_ELAPSED,WIN_MINIMIZE);
    now+=hz/4;launch(GO_ELAPSED);dispatch();
    assert(elapsed.live==2&&elapsed.alarms==2&&!shown(APP_ELAPSED)&&shown(APP_ELAPSED2));
    assert(elapsed.slot[0].id!=elapsed.slot[1].id);
    launch(GO_ELAPSED);
    assert(shown(APP_ELAPSED)&&foreground()==APP_ELAPSED&&elapsed.slot[0].id==id);
    now=0;
    assert(timer_dispatch(now)==TIMER_RAN&&elapsed.ready==1&&elapsed.alarms==1);
    // Pin a frame, interrupt the real app body after the heading, then
    // deliver an alarm before resuming the same drawing command stream.
    elapsed_snapshot();
    Bounds b=desk.windows[APP_ELAPSED].b;
    body_row=0;live_frames=1;begin_frame();irq++;
    assert(!apps[APP_ELAPSED].body(b)&&body_row==1);
    desk.dirty=0;
    dispatch();
    assert(!strcmp(elapsed.label[0].text,"1 s")&&desk.dirty&&elapsed.alarms==2);
    assert(!strcmp(elapsed.frame[0].text,"0 s"));
    frame_work.cursor.wake=irq;
    assert(apps[APP_ELAPSED].body(b)&&!recording->failed);
    live_frames=0;body_row=0;
    elapsed_snapshot();assert(!strcmp(elapsed.frame[0].text,"1 s"));
    now=4*hz+hz/2;
    assert(timer_dispatch(now)==TIMER_RAN&&elapsed.ready==3&&!elapsed.alarms);
    win_action(APP_ELAPSED2,WIN_CLOSE);
    dispatch();
    assert(!elapsed.slot[1].id&&elapsed.live==1&&elapsed.ready==1);
    dispatch();
    assert(elapsed.slot[0].alarm.due==5*hz&&elapsed.skipped==3&&elapsed.alarms==1);
    win_action(APP_ELAPSED,WIN_CLOSE);
    assert(!timers.head&&!elapsed.alarms);
    launch(GO_ELAPSED);dispatch();dispatch();
    assert(elapsed.live==1&&elapsed.slot[0].id!=id&&!strcmp(elapsed.label[0].text,"0 s"));
    ElapsedSlot *s=elapsed.slot;
    elapsed.caller=s;
    assert(elapsed_text(id,"stale",5)==N_STALE);
    assert(elapsed_text(s->id,"bad\n",4)==N_INVALID&&!strcmp(elapsed.label[0].text,"0 s"));
    assert(elapsed_wake(s->id,now+(UINT64_C(1)<<63))==N_INVALID);
    assert(s->alarm.due==now+hz&&elapsed.alarms==1);
    assert(elapsed_wake(s->id,now-1)==N_OK&&elapsed.alarms==1);
    elapsed.caller=NULL;
    assert(timer_dispatch(now)==TIMER_RAN&&elapsed.ready==1&&!elapsed.alarms);
    elapsed.caller=s;
    assert(elapsed_wake(s->id,now+2*hz)==N_OK&&!elapsed.ready&&elapsed.alarms==1);
    elapsed.caller=NULL;
    // Close during an interrupted body. Retirement cannot invalidate any
    // text or commands still needed by the old frame.
    elapsed_snapshot();begin_frame();live_frames=1;irq++;
    assert(!apps[APP_ELAPSED].body(b));
    win_action(APP_ELAPSED,WIN_CLOSE);dispatch();
    frame_work.cursor.wake=irq;
    assert(apps[APP_ELAPSED].body(b)&&!recording->failed&&!strcmp(elapsed.frame[0].text,"0 s"));
    live_frames=0;body_row=0;
    assert(!elapsed.live&&!elapsed.ready&&!elapsed.alarms&&!timers.head);
    assert(!live_pages&&!elapsed_memory());
}
static void test_install(void){
    for(unsigned i=0;i<STORE_ROWS;i++)available_versions[i]=1;
    launch(APP_STORE);store_snapshot();
    store_key(HID_U,0);store_key(HID_U,KEY_REPEAT);assert(downloads==1);
#ifdef NATIVE_TINYCC
    // Skip the compiler when wrapping from Elapsed to the filter.
    store_key(HID_UP,0);assert(store_selected==STORE_TINYCC);
#endif
    store_key(HID_UP,0);store_key(HID_I,0);assert(installed[3]==1);
    store_key(HID_DELETE,0);assert(!installed[3]);
    store_key(HID_UP,0);store_key(HID_I,0);assert(installed[2]==1);
    store_key(HID_DELETE,0);assert(!installed[2]);
    for(int i=STORE_AUDIO;i<STORE_ROWS;i++)store_key(HID_DOWN,0);
    assert(!store_selected);store_key(HID_I,0);
    assert(installed[0]==1);store_snapshot();store_key(HID_ENTER,0);dispatch();
    assert(live_pages==1&&elapsed_memory()==APP_PAGE&&(uintptr_t)elapsed.slot[0].step==(uintptr_t)code);
    assert(!strcmp(elapsed.label[0].text,"0 s"));
    available_versions[0]=2;
    nav_open(APP_STORE);store_snapshot();
    Bounds b=desk.windows[APP_STORE].b,r=store_button(b,0,1);
    store_click(b,r.x+1,r.y+1);
    assert(installed[0]==2);store_snapshot();store_key(HID_ENTER,0);dispatch();
    assert(live_pages==3&&elapsed_memory()==2*APP_PAGE&&elapsed.slot[0].step!=elapsed.slot[1].step);
    assert(!strcmp(elapsed.label[1].text,"0 sec"));
    nav_open(APP_STORE);store_snapshot();store_key(HID_DELETE,0);
    memset(source,0,sizeof source);
    assert(!installed[0]&&elapsed.live==2);
    now+=hz;
    assert(timer_dispatch(now)==TIMER_RAN);
    dispatch();dispatch();
    assert(!strcmp(elapsed.label[0].text,"1 s")&&!strcmp(elapsed.label[1].text,"1 sec"));
    assert(elapsed.slot[0].version==1&&elapsed.slot[1].version==2);
    elapsed_quiesce();
    assert(!live_pages&&!elapsed_memory());
    assert(!elapsed.live&&!elapsed.ready&&!elapsed.alarms&&!timers.head);
    bad=1;installed[0]=2;launch(GO_ELAPSED);
    assert(!live_pages&&!elapsed.live&&!elapsed.ready&&!strcmp(elapsed.label[0].text,"Package rejected"));
    win_action(APP_ELAPSED,WIN_CLOSE);
    nav_open(APP_STORE);store_snapshot();store_key(HID_DOWN,0);store_key(HID_I,0);
    assert(installed[1]);store_snapshot();store_key(HID_ENTER,0);
    assert(foreground()==APP_NOTEPAD&&pad.dirty&&!strcmp(pad.text,"int main(){return 2;}"));
    key_event(HID_F5,0);
    assert(pad.prompt==NOTE_C_RESULT&&!note_result.error&&note_result.value==2);
}
#ifdef NATIVE_TINYCC
static void test_tinycc_store(void){
    // Returning to Notepad must leave its current unsaved document intact.
    key_event(HID_ESC,0);
    installed[STORE_TINYCC]=1;
    store_focus(STORE_TINYCC+1);store_snapshot();
    Bounds b={0,0,WIN_MIN_W,WIN_MIN_H};
    begin_frame();body_row=0;
    assert(draw_store(b)&&!recording->failed);
    assert(store_enabled(STORE_TINYCC,0)&&!store_enabled(STORE_TINYCC,1));
    store_key(HID_DELETE,0);
    store_key(HID_ENTER,0);
    assert(!installed[STORE_TINYCC]&&foreground()==APP_STORE);
    Bounds r=store_button(b,STORE_TINYCC,1);
    store_key(HID_TAB,0);assert(!store_selected);
    store_click(b,r.x+1,r.y+1);
    assert(store_selected==STORE_TINYCC&&installed[STORE_TINYCC]);
    store_key(HID_ENTER,0);
    assert(foreground()==APP_NOTEPAD&&pad.dirty&&!strcmp(pad.text,"int main(){return 2;}"));
    nav_open(APP_STORE);
    r=store_button(b,STORE_TINYCC,2);
    store_click(b,r.x+1,r.y+1);
    assert(!installed[STORE_TINYCC]);
    store_key(HID_I,0);assert(installed[STORE_TINYCC]);
    terminal_store("remove tinycc");assert(!installed[STORE_TINYCC]);
    terminal_store("install tinycc");assert(installed[STORE_TINYCC]);
    terminal_store("list");
    assert(strstr(term.lines[(term.written+94)%96],"tinycc  installed 1  available 1"));
    puts("PASS TinyCC Store keyboard, mouse, Console, minimum size and document preservation");
}
#endif
int main(void){
    hz=1000000;
    object_tests();
    // Clang's function sanitizer reads a type marker just before the entry
    // point. Give the first raw ELF page a readable, non-executable prefix.
    uint8_t *mapping=mmap(NULL,APP_PAGE*3,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(mapping!=MAP_FAILED&&!mprotect(mapping,APP_PAGE,PROT_READ));
    code=mapping+APP_PAGE;
    screen=(Display){NULL,1920,1080,1920,0};
    uint32_t *arena=calloc(1,canvas_bytes());assert(arena);
    canvas_init(arena);desktop_start();
    test_windows();test_install();
#ifdef NATIVE_TINYCC
    test_tinycc_store();
#endif
    assert(!munmap(mapping,APP_PAGE*3));free(arena);
    printf("PASS Elapsed dual instances, wrap, stale IDs, interrupted frame, close, ELF pinning, v1/v2 replacement and removal (%zu host bytes)\n",sizeof elapsed);
}
