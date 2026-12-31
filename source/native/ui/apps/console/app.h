#include "program.h"
static unsigned sandbox_read(const char *path,uint8_t *buffer){
    const char *ext=path;
    for(const char *s=path;*s;s++)if(*s=='.')ext=s;
    if((!same_text(ext,".napp")&&!same_text(ext,".txt"))||!note_path(path))return 0;
    return program_read(path,buffer,NAPP_SOURCE);
}
#ifdef NATIVE_X64_HOST
static void terminal_nx64(const char *path){
    unsigned length,entry;
    uint8_t *file=terminal_image(path,&length,&entry);
    if(!file)return;
    int value=0;
    int rc=native_x64_run(file+NX64_HEADER,length,entry,&value);
    pages_put((uintptr_t)file);
    char line[60];
    if(rc==NX64_OPENED)terminal_line("Started x86-64 window.");
    else if(rc==NX64_RETURNED){
        if(*nx_output)terminal_line(nx_output);
        signed_number(append_text(line,"x86-64 returned "),value);
        terminal_line(line);
    }else terminal_line(nx_reason?nx_reason:"x86-64 unavailable.");
}
#endif
// All Console examples respect the same unsaved document and prompt.
static void terminal_example(const char *source,int is_c,const char *hint){
    if(pad.dirty||pad.prompt){terminal_line("Save or close the current Notepad document first.");return;}
    note_reset();
    copy_text(pad.text,sizeof pad.text,source);
    pad.source=is_c;pad.dirty=1;
    nav_open(APP_NOTEPAD);
    note_status(hint);
}
static void terminal_app_help(void){
    terminal_line("app example | edit | run /workspace/name.napp | status | stop");
#if defined(NATIVE_TINYCC) && defined(NATIVE_X64_HOST)
    terminal_line("app c    Open the C window example in Notepad");
#endif
#ifdef NATIVE_X64_HOST
    terminal_line("app run /workspace/name.nx64    Run a native x86-64 program");
#endif
}
static void terminal_app(const char *cmd){
    if(desk.borrowed)return;
    char line[78];
    if(same_text(cmd,"stop")){
        sandbox_stop();terminal_line("Local app stopped.");return;
    }
    if(same_text(cmd,"status")){
        if(!sandbox.active){terminal_line("No local app running.");return;}
        append_text(append_text(line,"Running    "),sandbox.program.title);
        terminal_line(line);
        number(append_text(line,"Dropped keys    "),sandbox.dropped);terminal_line(line);
        return;
    }
#if defined(NATIVE_TINYCC) && defined(NATIVE_X64_HOST)
    if(same_text(cmd,"c")){
        terminal_example(tiny_window_demo,1,"C window sample    /    Run > Run x86-64");
        return;
    }
#endif
    if(same_text(cmd,"edit")){
        terminal_example(sandbox_example,0,"Save a .napp or .txt copy. Launch with app run in Console.");
        return;
    }
    const uint8_t *source=(const uint8_t *)sandbox_example;
    unsigned bytes=sizeof sandbox_example-1;
    uint8_t buffer[NAPP_SOURCE];
    if(begins(cmd,"run ")){
#ifdef NATIVE_X64_HOST
        if(nx64_name(cmd+4)){terminal_nx64(cmd+4);return;}
#endif
        bytes=sandbox_read(cmd+4,buffer);
        if(!bytes){
            terminal_line("Use a readable .napp or .txt in /workspace, 1 to 4096 bytes.");
            return;
        }
        source=buffer;
    }else if(!same_text(cmd,"example")){
        terminal_app_help();
        return;
    }
    NappProgram candidate;
    unsigned error=napp_parse(&candidate,source,bytes);
    if(error){
        number(append_text(line,"Invalid NAPP 1 program at line "),error);
        terminal_line(line);return;
    }
    if(!hz){terminal_line("Clock unavailable.");return;}
    sandbox_activate(&candidate);
    terminal_line("Started local app.");
}
