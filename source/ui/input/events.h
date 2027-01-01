#ifdef NATIVE_TRACE
static uint64_t pointer_stamps[INPUT_QUEUE];
#endif
static void queue_input(UiInput e){
    unsigned next=(desk.tail+1)%INPUT_QUEUE;
    if(!e.key&&!e.wheel&&desk.head!=desk.tail){
        UiInput *p=desk.queue+(desk.tail+INPUT_QUEUE-1)%INPUT_QUEUE;
        // Keep the original press and release coordinates when a batch
        // contains motion as well as a button transition.
        unsigned prior=(desk.tail+INPUT_QUEUE-2)%INPUT_QUEUE;
        int stable=(desk.head+1)%INPUT_QUEUE==desk.tail ? desk.buttons==p->buttons :
            !desk.queue[prior].key&&desk.queue[prior].buttons==p->buttons;
        if(stable&&!p->key&&!p->wheel&&p->buttons==e.buttons){
#ifdef NATIVE_TRACE
            pointer_stamps[p-desk.queue]=trace_begin(TR_POINTER);
#endif
            *p=e;return;
        }
    }
    // A transfer can hold a command at the FIFO head. Drop the excess
    // report only. Never discard an older command or synthesize a click.
    if(next==desk.head){
        if(!e.key)desk.lost_pointer=1;
        desk.drops++;return;
    }
#ifdef NATIVE_TRACE
    if(!e.key)pointer_stamps[desk.tail]=trace_begin(TR_POINTER);
#endif
    desk.queue[desk.tail]=e;desk.tail=next;desk.action=ACTION_READY;
}
static void desktop_key(unsigned key,unsigned mods){queue_input((UiInput){.key=key,.mods=mods});}
static void desktop_mouse(int x,int y,int buttons,int wheel){
    queue_input((UiInput){0,0,grid_x(x),grid_y(y),buttons,wheel});
}
