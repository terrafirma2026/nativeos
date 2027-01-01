// Use the production Notepad menu, key routing, document and C subset.
#include "desktop_fixture.h"
int main(void){
    for(int i=0;i<APPS;i++){desk.order[i]=i;desk.windows[i].b=apps[i].initial;}
    key_event(HID_F5,0);assert(foreground()==APP_SETTINGS);
    const unsigned char sample[]="int main(void){\r\nint a=6;\r\nreturn a*7;\r\n}";
    note_sample(sample,sizeof sample-1);
    assert(foreground()==APP_NOTEPAD&&pad.dirty&&pad.source&&!*pad.path);
    assert(!strchr(pad.text,'\r')&&!opened);
    char copy[128];strcpy(copy,pad.text);
    key_event(HID_F5,KEY_REPEAT);assert(!pad.prompt);
    assert(!local_key(HID_F5,0)); // No execution while borrowing the desktop.
    key_event(HID_F5,0);
    assert(pad.prompt==NOTE_C_RESULT&&note_result.value==42&&!note_result.error);
    key_event(HID_ENTER,0);assert(!pad.prompt&&pad.dirty&&!strcmp(copy,pad.text));
    note_sample((const unsigned char*)"int main(){}",12);
    assert(!strcmp(copy,pad.text)&&strstr(pad.status,"Save"));
    key_event(HID_S,MOD_CTRL);
    assert(pad.prompt==NOTE_SAVE&&strstr(pad.name,"Untitled.c"));
    key_event(HID_F5,0);assert(pad.prompt==NOTE_SAVE);
    key_event(HID_ESC,0);assert(!pad.prompt);
    key_event(HID_R,MOD_ALT);assert(desk.menu==MENU_BAR&&menu_entry(0)->command==NOTE_CMD_RUN);
    key_event(HID_ENTER,0);assert(note_result.value==42&&pad.prompt==NOTE_C_RESULT);
    key_event(HID_ESC,0);
    strcpy(pad.text,"int main(){while(1){}}");
    key_event(HID_F5,0);assert(pad.prompt==NOTE_C_RESULT&&note_result.steps==NC_STEPS);
    assert(strstr(note_result.error,"Step limit"));
    key_event(HID_ENTER,0);
    strcpy(pad.text,"int main(){\nreturn 123/0;\n}");
    key_event(HID_F5,0);
    assert(note_result.line==2&&strstr(note_result.error,"zero"));
    key_event(HID_ESC,0);
    note_command(NOTE_CMD_GUIDE);
    key_event(HID_ENTER,0);assert(!pad.prompt&&pad.dirty&&!opened);
    assert(strstr(pad.text,"123/0"));
    assert(text_name("sample.NAPP"));
#ifdef NATIVE_TINYCC
    strcpy(pad.text,"int f(int x){return x*x;} int main(){return f(9);}");
    key_event(HID_R,MOD_ALT);
    assert(menu_entry(1)->command==NOTE_CMD_TINY);
    key_event(HID_DOWN,0);key_event(HID_ENTER,0);
    assert(pad.prompt==NOTE_C_RESULT&&note_compiler&&!note_result.error);
    assert(note_result.value==81&&pad.dirty&&!opened);
    key_event(HID_ESC,0);
    key_event(HID_F5,0);
    assert(!note_compiler&&note_result.error);
    key_event(HID_ESC,0);
#endif
    puts("PASS Notepad sample, unsaved protection, Run menu, local F5, save dialog, step budget and errors");
}
