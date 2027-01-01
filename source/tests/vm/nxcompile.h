// Disposable VM workspace only. Exercise the production Notepad cross
// compiler, process boundary and saved file without host-built objects.
static void vm_nxcompile(void){
#if defined(NATIVE_TINYCC) && defined(NATIVE_X64_HOST)
    // Store owns the compiler. Exercise removal, corruption and repair
    // on the same disposable volume as the real Notepad runs below.
    unsigned attrs[3],h,n;
    if(!store_installed(STORE_TINYCC)||ws_stat(TINY_FILE,0,attrs)||attrs[0]!=TINY_PACKAGE_BYTES)
        stop("VM compiler preinstall");
    if(!store_action(STORE_TINYCC,2)||ws_stat(TINY_FILE,0,attrs)!=2)stop("VM compiler removal");
    store_init();
    note_reset();
    copy_text(pad.text,sizeof pad.text,"int main(void){return 35;}");
    note_command(NOTE_CMD_BUILD);
    if(store_installed(STORE_TINYCC)||pad.prompt)stop("VM removed compiler");
    note_run();
    if(note_result.error||note_result.value!=35)stop("VM independent C subset");
    note_confirm();
    if(!store_action(STORE_TINYCC,1))stop(store_status);
    uint8_t byte;
    if(ws_open(TINY_FILE,3,&h)||ws_io(h,0,0,&byte,1,&n)||n!=1)stop("VM compiler fixture read");
    byte^=1;
    if(ws_io(h,1,0,&byte,1,&n)||n!=1||ws_close(h))stop("VM compiler fixture write");
    note_command(NOTE_CMD_TINY);
    if(store_installed(STORE_TINYCC)||!note_result.error||!same_text(note_result.error,"TinyCC verification failed. Reinstall from Store."))
        stop("VM compiler digest check");
    note_confirm();
    if(!store_action(STORE_TINYCC,1))stop(store_status);
    store_init();
    note_command(NOTE_CMD_TINY);
    if(note_result.error)stop(note_result.error);
    if(note_result.value!=35)stop("VM TinyCC RV64 result");
    note_confirm();
    static const char source[]="#include <stdio.h>\nint x=7,y; int square(int n){return n*n;}"
        "int main(void){puts(\"Native\");y+=square(x);return y-7;}";
    const char *path=HOME_PATH "/vm.nx64";
    note_reset();
    copy_text(pad.text,sizeof pad.text,source);pad.dirty=1;
    note_command(NOTE_CMD_X64);
    if(note_result.error)stop(note_result.error);
    if(pad.prompt!=NOTE_C_RESULT||note_result.value!=42||!pad.dirty||!same_text(note_result.output,"Native"))
        stop("VM Notepad x86-64 run");
    note_confirm();
    note_command(NOTE_CMD_BUILD);
    if(pad.prompt!=NOTE_SAVE||!pad.executable)stop("VM Notepad build prompt");
    copy_text(pad.name,sizeof pad.name,path);
    note_confirm();
    if(pad.prompt||*pad.path||!pad.dirty||!same_text(pad.text,source)||!ws_idle())
        stop("VM Notepad export modified source");
    int written=term.written;
    terminal_app("run " HOME_PATH "/vm.nx64");
    if(term.written%96!=(written+2)%96||!same_text(term.lines[written%96],"Native")||
       !same_text(term.lines[(written+1)%96],"x86-64 returned 42")||ws_change(13,path,NULL))
        stop("VM NX64 reload or cleanup");
    note_reset();
    // Compile a real C window. The first timeout changes the label, Space
    // changes the bar, and Enter exits just this instance with a nonzero result.
    static const char window[]="#include <native.h>\n"
        "int main(void){unsigned e=native_event();"
        "if(e==NW_ENTER)return 1;"
        "native_window(\"Demo\");"
        "if(e==NW_OPEN)native_after(50);"
        "if(e==NW_TIMER){native_line(0,\"{Ready}\");native_state[0]=5;}"
        "if(e==NW_SPACE)native_state[0]++;"
        "native_bar(native_state[0],10);return 0;}";
    copy_text(pad.text,sizeof pad.text,window);pad.dirty=1;
    vm_elapsed_start(GO_ELAPSED);
    NativeInstance other=elapsed.slot[0].id;
    uint64_t free_pages=available;
    note_command(NOTE_CMD_X64);
    if(note_result.error)stop(note_result.error);
    if(!other||!nx_local.code||pad.prompt||!pad.dirty||!sandbox.native||!sandbox.armed||
       foreground()!=APP_SANDBOX||!same_text(sandbox.program.title,"Demo"))stop("VM C window start");
    uint64_t until=ordered_time()+2*hz;
    while(sandbox.armed||sandbox_ready()){
        if(!tick_before(ticks(),until))stop("VM C window alarm");
        engine_dispatch();
        if(sandbox.armed)engine_wait(until,0);
    }
    sandbox_snapshot();
    if(!same_text(sandbox_view.line[0],"{Ready}")||sandbox_view.level!=5)stop("VM C window reply");
    desktop_key(HID_SPACE,0);vm_elapsed_pump();
    if(!sandbox.native||sandbox.state.r[0]!=6)stop("VM C window key");
    desktop_key(HID_ENTER,0);vm_elapsed_pump();
    if(sandbox.active||nx_local.code||sandbox_ready()||timer_cancel(&sandbox.alarm)||
       !elapsed.alarms||elapsed.slot[0].id!=other||available!=free_pages)stop("VM C window cleanup");
    nav_open(APP_ELAPSED);desktop_key(HID_W,MOD_CTRL);vm_elapsed_pump();
    if(elapsed.live)stop("VM C window cleanup");
    note_reset();
#endif
}
