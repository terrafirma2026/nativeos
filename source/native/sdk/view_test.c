// Host-only check against the current resumable window bodies.
// Elapsed supplies content. Only the host records drawing operations.
static unsigned view_irq, view_due;
#define DISPLAY_WAKE() view_irq
#define DISPLAY_DUE() view_due
#include "tests/ui/desktop_fixture.h"
#include "native.h"

static struct {
    char pending[N_TEXT_MAX+1], frame[N_TEXT_MAX+1];
    uint64_t alarm;
    unsigned updates;
} view_model;

static int32_t capture_text(NativeInstance id,const char *p,uint32_t n){
    assert(id==1 && n<=N_TEXT_MAX);
    memcpy(view_model.pending,p,n);
    view_model.pending[n]=0;
    view_model.updates++;
    return N_OK;
}
static int32_t capture_alarm(NativeInstance id,uint64_t when){
    assert(id==1);
    view_model.alarm=when;
    return N_OK;
}
static const NativeServices services={
    sizeof services,N_APP_MAJOR,N_APP_MINOR,N_TEXT|N_ALARM,
    1000000,capture_text,capture_alarm
};
static int elapsed_body(Bounds b){
    const int x=b.x+24,y=b.y+APP_TOP+32,end=b.x+b.w-24;
    if(!body_row){
        memcpy(view_model.frame,view_model.pending,sizeof view_model.frame);
        label(x,y,end,22,FG,"Elapsed");
        if(body_pause(1))return 0;
    }
    begin_layer();
    label(x,y+38,end,22,BLUE,view_model.frame);
    return 1;
}
static const WindowView example_view={
    .name="Elapsed",.initial={176,100,744,504},.body=elapsed_body
};
static int record_start(unsigned interrupt,unsigned due){
    begin_frame();
    body_row=0;
    frame_work.cursor.wake=view_irq;
    view_irq+=interrupt;
    view_due=due;
    return example_view.body(example_view.initial);
}
static void verify_pause(int deadline,SceneList *expected){
    void *state=calloc(1,native_app_info.state_bytes);
    assert(state);
    view_model.updates=0;
    NativeEvent event={sizeof event,N_OPEN,0,0};
    assert(native_app_step(&services,1,state,&event)==N_OK);
    assert(!strcmp(view_model.pending,"0 s"));
    assert(record_start(0,0) && !recording->failed && recording->nlayers==2);
    *expected=*recording;
    assert(!record_start(!deadline,deadline) && body_row==1);
    // Simulate a new publication while the previous content is pinned.
    // No application code runs inside elapsed_body().
    event=(NativeEvent){sizeof event,N_TIMER,view_model.alarm,view_model.alarm};
    assert(native_app_step(&services,1,state,&event)==N_OK);
    assert(!strcmp(view_model.pending,"1 s") && !strcmp(view_model.frame,"0 s"));
    view_due=0;
    frame_work.cursor.wake=view_irq;
    assert(example_view.body(example_view.initial) && !recording->failed);
    assert(recording->used==expected->used && recording->nlayers==expected->nlayers);
    for(unsigned i=0;i<expected->nlayers;i++)assert(layer_matches(expected,recording,i));
    assert(record_start(0,0) && !recording->failed && recording->nlayers==2);
    assert(layer_matches(expected,recording,0) && !layer_matches(expected,recording,1));
    assert(!strcmp(view_model.frame,"1 s") && view_model.updates==2);
    event=(NativeEvent){sizeof event,N_CLOSE,event.now,0};
    assert(native_app_step(&services,1,state,&event)==N_OK);
    free(state);
}
int main(void){
    screen=(Display){NULL,1920,1080,1920,0};
    uint32_t *ram=calloc(1,canvas_bytes());
    SceneList *expected=malloc(sizeof *expected);
    assert(ram && expected);
    canvas_init(ram);
    desktop_start();
    fixture_machine();
    viewport=desktop_view;
    live_frames=1;
    verify_pause(0,expected);
    verify_pause(1,expected);
    free(expected);
    free(ram);
    puts("PASS Elapsed host view, IRQ and deadline pauses, next-frame text update");
}
