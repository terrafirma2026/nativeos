#include "../desktop/desktop.h"
static const CpuTopology *hw_topology(void){return &cpu_topology;}
static unsigned hw_load(unsigned index){return loads[index];}
#include "hardware.h"

static const char *ui_power(int off){
    if(!off&&!lab_can_reboot())return "Restart is unavailable on this platform.";
    if(off&&!can_shutdown())return "Shutdown is unavailable on this platform.";
    if(!power_request(off?2:1))return "Power action already in progress.";
    return NULL;
}

extern int lab_board(unsigned,unsigned char *,unsigned);
static int ui_diagnostic(unsigned code,unsigned char *buf,unsigned cap){return lab_board(code,buf,cap);}
static unsigned long long ui_ms(void){return lab_time();}
// Show only the keys held right now, locally, during the F11 check.
static int ui_keys(char *out){
    static const char mods[][8]={"L Ctrl","L Shift","L Alt","L Win","R Ctrl","R Shift","R Alt","R Win"};
    static const char special[][12]={"Enter","Esc","Backspace","Tab","Space","-","=","[","]","\\","#",";","'","\x60",",",".","/","Caps Lock",
        "F1","F2","F3","F4","F5","F6","F7","F8","F9","F10","F11","F12","PrtSc","Scroll Lock","Pause",
        "Insert","Home","PgUp","Delete","End","PgDn","Right","Left","Down","Up","Num Lock",
        "Num /","Num *","Num -","Num +","Num Enter","Num 1","Num 2","Num 3","Num 4","Num 5","Num 6","Num 7",
        "Num 8","Num 9","Num 0","Num .","ISO","Menu","Power","Num ="};
    char buf[180]={0},*p=buf;
    for(unsigned k=0;k<xhost_count;k++)for(unsigned i=0;i<xhosts[k].used;i++){
        XSlot *s=xhosts[k].slots_used[i];
        if(!s)continue;
        if(!s->ready||s->retiring||!(s->protocol&1))continue;
        BootKeyboard *kb=&s->keyboard;
        for(unsigned j=0;j<8&&p<buf+160;j++)if(kb->mods&(1u<<j))
            p=append_text(append_text(p,mods[j]),"   ");
        for(unsigned j=0;j<6&&p<buf+160;j++){
            unsigned k=kb->held[j];
            if(k<4)continue;
            if(k<40)*p++="ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890"[k-4];
            else if(k<104)p=append_text(p,special[k-40]);
            else p=number(append_text(p,"HID "),k);
            p=append_text(p,"   ");
        }
    }
    if(same_text(out,buf))return 0;
    copy_text(out,sizeof buf,buf);return 1;
}
static int ui_frequency(unsigned target){
    unsigned values[4]={0};
    if(!lab_frequency(target,values))return 0;
    desk.last_target=values[0];return 1;
}
#include "ui/adapters/wifi.h"
static void saver_redraw(void){desk.dirty=1;}
// Check held keys only when the timer expires. Do not interrupt a drag,
// an outstanding shortcut, a queued input batch or a display mode trial.
static int saver_busy(void){
    if(desk.buttons||desk.drag||panel.buttons||desk.head!=desk.tail||ui_mode_trial())return 1;
    for(unsigned h=0;h<xhost_count;h++)for(unsigned i=0;i<xhosts[h].used;i++){
        const XSlot *s=xhosts[h].slots_used[i];
        if(!s||s->retiring||!s->ready||!s->protocol)continue;
        if(s->keyboard.mods||s->keyboard.wake_held||(s->mouse&&s->mouse->buttons))return 1;
        for(unsigned j=0;j<6;j++)if(s->keyboard.held[j])return 1;
    }
    return 0;
}
static void saver_sample(uint64_t now){
    if(!desk.blank_minutes&&!saver.minutes)return;
    if(saver.activity||saver.minutes!=desk.blank_minutes){
        saver.activity=0;
        saver.minutes=desk.blank_minutes;
        saver.deadline=now+ticks_seconds(60u*saver.minutes);
        if(saver.blank){saver.blank=0;saver_redraw();}
    }else if(!saver.blank&&!tick_before(now,saver.deadline)&&!saver_busy()){
        saver.blank=1;
        saver_redraw();
    }
}
static void ui_metrics(void){
    UINT64 now=ticks();
    saver_sample(now);
    mouse_rates(now);
    desk.up=(now-network_epoch)/hz;
    if(wall_valid){
        unsigned minutes=(wall_seconds(now)/60)%1440;
        char *p=desk.time;
        if(minutes<600)*p++='0';
        p=number(p,minutes/60);*p++=':';
        if(minutes%60<10)*p++='0';
        number(p,minutes%60);
    }else copy_text(desk.time,sizeof desk.time,"--:--");
    desk.rx=frames;desk.tx=sent;desk.acks=acks;
    if(panel.freq_limit&&shown(APP_SETTINGS)&&desk.section==SEC_CPU)ui_frequency(0);
}
