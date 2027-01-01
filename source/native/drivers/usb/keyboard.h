// Standard HID keyboard reports carry the GUI keys only in the modifier byte.
// Keep tap tracking local to each keyboard. A shortcut cancels the tap
// even when its regular key is released before the modifier.
#include "keys.h"
#include "core/timers/units.h"
typedef struct {
    unsigned char held[6],mods,gui_tap,repeat,wake_held;
    uint64_t due;
} BootKeyboard;

static int repeatable(unsigned k){
    return (k>=HID_A&&k<=HID_0)||k==HID_BACKSPACE||(k>=HID_SPACE&&k<=HID_SLASH)||(k>=HID_HOME&&k<=HID_KP_PLUS)||
           (k>=HID_KP_1&&k<=HID_ISO)||k==HID_KP_EQUAL;
}
static int key_present(const unsigned char *keys,unsigned count,unsigned key){
    for(unsigned i=0;i<count;i++)if(keys[i]==key)return 1;
    return 0;
}
static void keyboard_tick(BootKeyboard *kb,uint64_t now,uint64_t rate){
    if(!kb->due||tick_before(now,kb->due))return;
    desktop_key(kb->repeat,kb->mods|KEY_REPEAT);
    kb->due=now+ticks_for(rate,1,30);
}
static unsigned keyboard_report(BootKeyboard *kb,const unsigned char data[8],uint64_t now,uint64_t rate){
    const unsigned char *keys=data+2;
    unsigned mods=data[0],gui=mods&MOD_GUI,actions=0;
    int busy=0,previous=0,held=0;
    // A rollover report has no reliable key array. Preserve held keys
    // until a valid report so recovery cannot synthesize a second press.
    for(unsigned j=0;j<6;j++){
        if(keys[j]&&keys[j]<HID_A){
            kb->due=kb->gui_tap=0;kb->mods=mods;return 0;
        }
        busy|=keys[j];
        previous|=kb->held[j];
        held|=keys[j]==kb->repeat;
    }
#ifdef NATIVE_SAVER_H
    // Consume the entire waking chord, including modifiers and GUI release.
    // The next ordinary press starts with no tap or repeat in flight.
    if(kb->wake_held||((busy||mods||previous||kb->mods)&&saver_input())){
        *kb=(BootKeyboard){.wake_held=!!(busy||mods)};
        return 0;
    }
#endif
    if(kb->gui_tap&&!busy&&!mods){desktop_key(kb->gui_tap,0);actions++;}
    if(!gui||busy||previous||mods!=gui||gui==MOD_GUI)kb->gui_tap=0;
    else if(!kb->mods)kb->gui_tap=gui==MOD_LEFT_GUI?HID_LEFT_GUI:HID_RIGHT_GUI;
    else if(kb->mods!=mods)kb->gui_tap=0;
    if(!held||(mods&MOD_SHORTCUT))kb->due=0;
    kb->mods=mods;
    for(unsigned j=0;j<6;j++){
        unsigned k=keys[j];
        if(k<HID_A||k>=0xe0||key_present(kb->held,6,k)||key_present(keys,j,k))continue;
        kb->repeat=k;
        kb->due=repeatable(k)&&!(mods&MOD_SHORTCUT)?now+ticks_for(rate,400,1000):0;
        desktop_key(k,mods);actions++;
    }
    for(unsigned j=0;j<6;j++)kb->held[j]=keys[j];
    return actions;
}
