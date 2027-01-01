// Compile the visible document. Export writes a new file only when requested.
#include "dev/cc.h"
static NativeCResult note_result;
enum { NOTE_SUBSET,NOTE_RV64,NOTE_X64,NOTE_BUILD };
static int note_compiler;
#ifdef NATIVE_TINYCC
#include "dev/tiny/rv.h"
static void note_tiny_run(int mode){
    if(pad.prompt||desk.borrowed)return;
    note_compiler=mode;
    int opened=0;
#if __STDC_HOSTED__
    static unsigned char guest[RV_RAM];
    void (*turn)(void)=NULL;
#else
    uint64_t base=pages_get(RV_RAM/4096,0);
    unsigned char *guest=(unsigned char *)(uintptr_t)base;
    void (*turn)(void)=device_turn;
#endif
    if(mode==NOTE_RV64)tiny_run(pad.text,str_count(pad.text),&note_result,guest,turn);
    else{
        TinyImage im=tiny_x64(pad.text,str_count(pad.text),&note_result,guest,turn);
        if(im.file&&mode==NOTE_BUILD){
            ws_save_begin();
            if(!ws_idle())note_status("Storage busy. Try again.");
            else if(note_publish(pad.name,im.file,im.length,0))
                note_status("Built .nx64. Use app run or driver load in Console.");
            ws_save_end();
            if(shown(APP_FILES)&&browser.mode==FILE_LIST)file_list();
        }
#ifdef NATIVE_X64_HOST
        if(im.file&&mode==NOTE_X64){
            int result=0;
            int rc=native_x64_run(im.file+NX64_HEADER,im.length-NX64_HEADER,im.entry,&result);
            if(rc==NX64_OPENED)opened=1;
            else if(rc==NX64_RETURNED){
                note_result.value=result;
                copy_text(note_result.output,sizeof note_result.output,nx_output);
            }else note_result.error=nx_reason?nx_reason:"x86-64 unavailable";
        }
#endif
    }
#if !__STDC_HOSTED__
    if(base)pages_put(base);
#endif
    if(!note_result.error)pad.source=1;
    if(!note_result.error&&(mode==NOTE_BUILD||opened))return;
    pad.prompt=NOTE_C_RESULT;
}
#endif
static void note_run(void){
    if(pad.prompt||desk.borrowed)return;
    note_compiler=NOTE_SUBSET;
    // The desktop task keeps the document pinned during dispatch. No
    // borrowed input is allowed to edit it during a compiler checkpoint.
#if !__STDC_HOSTED__
    native_c_steps(pad.text,str_count(pad.text),&note_result,device_turn);
#else
    native_c_run(pad.text,str_count(pad.text),&note_result);
#endif
    if(!note_result.error)pad.source=1;
    pad.prompt=NOTE_C_RESULT;
}
static inline void note_sample(const unsigned char *source,unsigned length){
    nav_open(APP_NOTEPAD);
    if(pad.dirty||pad.prompt){
        note_status("Save or discard this document before opening the sample.");return;
    }
    if(!native_c_validate((const char *)source,length)){
        note_status("The C sample is unavailable.");return;
    }
    note_reset();
    unsigned size=0;
    for(unsigned i=0;i<length;i++){
        if(source[i]=='\r'&&i+1<length&&source[i+1]=='\n')continue;
        pad.text[size++]=source[i]=='\r'?'\n':(char)source[i];
    }
    pad.text[size]=0;pad.source=1;pad.dirty=1;
    note_status("Sample copy   /   F5 runs the C subset");
}
static void note_result_dialog(Bounds d){
    int x=d.x+18,right=d.x+d.w-18;
    if(pad.prompt==NOTE_C_GUIDE){
        label(x,d.y+31,right,19,FG,"Run C subset   /   F5");
        label(x,d.y+58,right,16,DESK_DIM,"int main(void) { int x = 6; return x * 7; }");
        label(x,d.y+84,right,16,DESK_DIM,"Integers, puts, if, for, while. Use braces and initialize locals.");
        label(x,d.y+126,d.x+392,16,DESK_DIM,"2 KiB of source   /   4096 steps");
    }else{
        char line[96];
        label(x,d.y+31,right,19,FG,note_compiler>=NOTE_X64?
              (note_result.error?"TinyCC x86-64   /   Stopped":"TinyCC x86-64   /   Finished"):note_compiler?
              (note_result.error?"TinyCC   /   Stopped":"TinyCC   /   Finished"):
              (note_result.error?"C subset   /   Stopped":"C subset   /   Finished"));
        if(note_result.error){
            if(note_compiler)append_text(line,note_compiler==NOTE_RV64?"RV64 guest":"x86-64 target");
            else number(append_text(line,"Line "),note_result.line);
            label(x,d.y+60,right,17,WARM,line);
            label(x,d.y+88,right,17,FG,note_result.error);
        }else{
            signed_number(append_text(line,"Returned "),note_result.value);
            label(x,d.y+60,right,17,GREEN,line);
            label(x,d.y+88,right,17,FG,note_result.output);
        }
        append_text(number(line,note_result.steps),note_compiler>=NOTE_X64?" compiler instructions":
                    note_compiler?" guest instructions":" steps");
        label(x,d.y+126,d.x+392,16,DESK_DIM,line);
    }
    paint_button(d,dialog_buttons[DIALOG_APPLY],"OK",1);
}
