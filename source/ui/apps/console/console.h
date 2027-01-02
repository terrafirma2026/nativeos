#include "services/console/commands.h"
#include "services/reports/commands.h"
// Local command interpreter. Share board, CPU and mount services without
// running an SSH client or giving boot-variable access to a local keyboard.
static struct {
    char lines[96][77],input[74],previous[74];
    int written,scroll;Editor editor;
} term;
static char *terminal_row(void){
    char *row=term.lines[term.written%96];
    term.written=(term.written+1)%192;
    if(!term.written)term.written=96;
    term.scroll=0;
    return row;
}
static void terminal_line(const char *s){copy_text(terminal_row(),77,s);}
static void terminal_text(const char *s){
    while(*s){
        char *row=terminal_row();
        unsigned n=0;
        while(*s&&*s!='\n'&&n<76){
            if(*s!='\r')row[n++]=*s;
            s++;
        }
        if(*s=='\n')s++;
        row[n]=0;
    }
}
static void terminal_report(unsigned code){
    unsigned char buf[3072];
    int n=ui_diagnostic(code,buf,sizeof buf-1);
    if(n<0)n=-n;
    if(!n||n>=(int)sizeof buf){terminal_line("Unavailable");return;}
    buf[n]=0;terminal_text((char*)buf);
}
#ifdef NATIVE_ELAPSED_HOST_H
#include "packages/list.h"
static void terminal_store(const char *cmd){
    uint8_t index;
    int op=store_parse(cmd,__builtin_strlen(cmd),&index);
    if(op<0||index>=STORE_ROWS){
        terminal_line("store list | refresh | install NAME | update NAME | remove NAME");
        char names[77],*p=append_text(names,"Names");
        for(unsigned i=0;i<STORE_ROWS;i++)p=append_text(append_text(p,"   "),store_items[i].id);
        terminal_line(names);
        return;
    }
    if(op)store_action(index,op);
    else for(unsigned i=0;i<STORE_ROWS;i++){
        char line[80],*p=append_text(line,store_items[i].id);
        p=number(append_text(p,"  installed "),store_installed(i));
        number(append_text(p,"  available "),store_available(i));
        terminal_line(line);
    }
    terminal_line(store_status);
}
static void terminal_elapsed(void){
    char line[100],*p=number(append_text(line,"Live timers "),elapsed.live);
    p=number(append_text(p,"   alarms "),elapsed.alarms);
    p=number(append_text(p,"   host bytes "),sizeof elapsed);
    number(append_text(p,"   skipped "),elapsed.skipped);
    terminal_line(line);
    p=number(append_text(line,"Max delay "),elapsed.worst_late);
    p=number(append_text(p," ticks   max step "),elapsed.worst_step);
    append_text(p," ticks");terminal_line(line);
#ifndef PANEL_TEST
    number(append_text(line,"Private app bytes "),elapsed_memory());
    terminal_line(line);
#endif
}
#endif
#ifdef NATIVE_TIMER_H
#include "app.h"
#endif
#if defined(NATIVE_X64_HOST)||defined(NATIVE_USB_MODULES)
#include "drivers.h"
#endif
#include "devices.h"
// Tab completion and launch dispatch use the same command names.
static const struct {char name[10];uint8_t target;} terminal_commands[]={
    {"files",GO_HOME},{"computer",GO_COMPUTER},{"notepad",APP_NOTEPAD},{"monitor",APP_MONITOR},
    {"model",0},
    {"settings",GO_SETTINGS+SEC_SYSTEM},{"elapsed",GO_ELAPSED},{"store",APP_STORE},
    {"help",0},{"devices",0},{"status",0},{"net",0},{"cpu",0},{"temp",0},{"freq",0},{"mem",0},{"fs",0},{"ls",0},{"app",0},
#if defined(NATIVE_X64_HOST)||defined(NATIVE_USB_MODULES)
    {"driver",0},
#endif
#ifdef BOARD_IR
    {"ir",0},
#endif
    {"dma",0},{"board",0},{"usb",0},{"audio",0},{"wifi",0},{"pci",0},{"rtc",0},{"sensors",0},
    {"sata",0},{"watchdog",0},{"clear",0},{"exit",0}
};
enum { TERMINAL_COMMANDS=sizeof terminal_commands/sizeof terminal_commands[0] };
static void terminal_run(void){
    char v[120],*p;
    char *s=term.previous;
    copy_text(s,sizeof term.previous,term.input);term.input[0]=0;edit_reset(&term.editor,term.input,0);
    append_text(append_text(v,"> "),s);terminal_line(v);
    if(!*s)return;
    for(unsigned i=0;i<TERMINAL_COMMANDS;i++){
        if(terminal_commands[i].target&&same_text(s,terminal_commands[i].name)){
            nav_open(terminal_commands[i].target);return;
        }
    }
    if(same_text(s,"clear"))term.written=0;
    else if(same_text(s,"help")){
        terminal_line(panel.freq_limit?"status   net   cpu   temp   freq [percent|max]   mem   fs   ls [path]":
                                     "status   net   cpu   temp   freq   mem   fs   ls [path]");
        terminal_line("devices [first ID]    List devices, parents, drivers and interrupts");
        terminal_line("board    usb   gpu   audio   wifi   pci   rtc    sensors    sata   watchdog");
#ifdef BOARD_IR
        terminal_line("ir [learn | off]    Infrared navigation");
#endif
#ifdef BOARD_HDMI_INPUT
        terminal_line("hdmi [on | stream | grab | save | discard | stop | off]");
#endif
        terminal_line("dma    All channels | dma reads N (both), desktop N or remote N (0..3)");
        terminal_line("files    computer    notepad    monitor    settings    clear    exit");
        terminal_line(MODEL_USAGE);
        terminal_line("elapsed [stats]    store [list | refresh | install | update | remove]");
#ifdef NATIVE_TIMER_H
        terminal_app_help();
#endif
#if defined(NATIVE_X64_HOST)||defined(NATIVE_USB_MODULES)
        terminal_line("driver    Manage local drivers. Type driver for help.");
#endif
    }else if(same_text(s,"devices")||begins(s,"devices "))terminal_devices(s[7]?s+8:"");
    else if(same_text(s,"model")||begins(s,"model ")){
        const char *args=s[5]?s+6:s+5;
        uint8_t buf[320];
        int n=lab_model(args,buf,sizeof buf-1,0);
        buf[n<0?-n:n]=0;terminal_text((char *)buf);
    }
    else if(same_text(s,"exit"))win_action(APP_CONSOLE,WIN_CLOSE);
#if defined(NATIVE_X64_HOST)||defined(NATIVE_USB_MODULES)
    else if(same_text(s,"driver")||begins(s,"driver "))terminal_driver(s[6]?s+7:"");
#endif
#ifdef NATIVE_TIMER_H
    else if(same_text(s,"app")||begins(s,"app "))terminal_app(s[3]?s+4:"");
#endif
#ifdef NATIVE_ELAPSED_HOST_H
    else if(same_text(s,"elapsed stats"))terminal_elapsed();
    else if(begins(s,"store "))terminal_store(s+6);
#endif
#ifdef BOARD_IR
    else if(same_text(s,"ir"))terminal_line(board_ir(0));
    else if(same_text(s,"ir learn"))terminal_line(board_ir(1));
    else if(same_text(s,"ir off"))terminal_line(board_ir(-1));
#endif
#ifdef BOARD_HDMI_INPUT
    else if(same_text(s,"hdmi"))terminal_line(board_hdmi(0));
    else if(same_text(s,"hdmi on"))terminal_line(board_hdmi(1));
    else if(same_text(s,"hdmi stream"))terminal_line(board_capture(&(VideoSink){0}));
    else if(same_text(s,"hdmi stop"))terminal_line(board_capture_stop(0));
    else if(same_text(s,"hdmi grab"))terminal_line(board_snapshot(0));
    else if(same_text(s,"hdmi save"))terminal_line(board_snapshot(1));
    else if(same_text(s,"hdmi discard"))terminal_line(board_snapshot(-1));
    else if(same_text(s,"hdmi off"))terminal_line(board_hdmi(-1));
#endif
    else if(same_text(s,"ls")||begins(s,"ls ")){
        unsigned h,a[3];char name[257]={0};
        if(!ws_idle()||ws_open(s[2]?s+3:"/",64,&h)){terminal_line("Folder unavailable or busy");return;}
        for(unsigned i=0;i<64;i++){
            if(ws_next(h,name,a))break;
            terminal_line(name);
            if(i==63)terminal_line("First 64 entries shown. Use Files for more.");
        }
        ws_close(h);
    }else if(same_text(s,"net")||same_text(s,"status")){
        if(s[0]=='s'){
            terminal_line(NATIVE_MODE("   /   Boot services exited"));
            append_text(number(append_text(v,"Uptime "),desk.up)," s");terminal_line(v);
        }
        p=number(append_text(ui_ip(v),"   "),panel.mbps);
        p=append_text(p," Mbps   RX ");p=number(p,desk.rx);number(append_text(p,"   TX "),desk.tx);terminal_line(v);
    }else if(same_text(s,"fs")){
        for(int i=0;i<4;i++)if(panel.total[i]){
            p=append_text(v,i==0?"Workspace  ":i==1?"EFI  ":"USB  ");
            p=capacity(p,panel.available[i],i==1);p=append_text(p," free / ");
            capacity(p,panel.total[i],i==1);terminal_line(v);
        }
    }else if(same_text(s,"cpu")||same_text(s,"temp")||same_text(s,"freq")||begins(s,"freq ")){
        if(begins(s,"freq ")){
            if(!panel.freq_limit){terminal_line("Frequency is read-only on this CPU.");return;}
            unsigned target=frequency_parse(s+5,str_count(s+5),panel.freq_limit);
            if(target==UINT32_MAX||!ui_frequency(target)){
                terminal_line("Request unavailable. Try freq 50% or freq max.");return;
            }
        }
        else if(panel.freq_limit&&!ui_frequency(0))desk.last_target=0;
        p=append_text(v,"Core 0   ");
        p=panel.mhz?append_text(number(p,panel.mhz)," MHz"):append_text(p,"--");
        p=append_text(p,"   /   ");
        p=panel.temperature?append_text(number(p,panel.temperature)," C"):append_text(p,"--");
        if(panel.freq_limit&&desk.last_target)
            append_text(number(append_text(p,"   /   Target "),desk.last_target),frequency_unit(panel.freq_limit));
        terminal_line(v);
    }else{
        unsigned code=lab_board_command(s,str_count(s),1);
        if(code)terminal_report(code);
        else terminal_line("Unknown command. Type help.");
    }
}
static Scroll console_scroll(Bounds b){
    int rows=clamp_value((b.h-134-MENU_BAR_H)/24,1,20);
    return scroll_rows(b,b.y+APP_TOP+12,24,rows,term.written>96?96:term.written,&term.scroll,1);
}
static int terminal_close(void){
    term.input[0]=0;term.editor=(Editor){0};return 1;
}
static void terminal_key(int k,int mods){
    if(k==HID_ESC&&!term.input[0]){win_action(APP_CONSOLE,WIN_CLOSE);return;}
    if(k==HID_ENTER)terminal_run();
    else if(k==HID_UP||k==HID_DOWN||k==HID_ESC){
        copy_text(term.input,sizeof term.input,k==HID_UP?term.previous:"");edit_reset(&term.editor,term.input,0);
    }
    else if(k==HID_TAB){
        const char *match=NULL;
        for(unsigned j=0;j<TERMINAL_COMMANDS;j++)if(begins(terminal_commands[j].name,term.input)){
            if(match)return;
            match=terminal_commands[j].name;
        }
        if(match){copy_text(term.input,sizeof term.input,match);edit_reset(&term.editor,term.input,0);}
    }
    else if(k==HID_PAGE_UP||k==HID_PAGE_DOWN||((mods&MOD_CTRL)&&(k==HID_HOME||k==HID_END)))
        scroll_key(console_scroll(desk.windows[APP_CONSOLE].b),k);
    else if((mods&MOD_CTRL)&&k==HID_L){term.written=0;term.scroll=0;}
    else line_edit(&term.editor,term.input,sizeof term.input,k,mods);
}

static int draw_terminal(Bounds b){
    int x=b.x+20,y=b.y+APP_TOP+30,end=b.x+b.w-20;
    Scroll scroll=console_scroll(b);
    int rows=scroll.rows,available_lines=term.written>96?96:term.written;
    int last=term.written-term.scroll,first=last-rows;
    if(first<term.written-available_lines)first=term.written-available_lines;
    if(!body_row)begin_layer();
    y+=body_row*24;
    for(int i=first+body_row;i<last;i++){
        const char *s=term.lines[i%96];
        label(x,y,end-8,17,s[0]=='>'?BLUE:FG,s);y+=24;
        if(body_pause(i-first+1))return 0;
    }
    scroll_draw(scroll);
    y=b.y+b.h-52;
    box(x-6,y-23,b.w-28,34,0x0b111f);
    label(x,y,x+20,18,GREEN,">");
    draw_edit(term.editor,term.input,x+22,y,end,18,foreground()==APP_CONSOLE);
    statusbar(b,"Local console     /     help for commands     /     Up to recall     /     PgUp and PgDn to scroll");
    return 1;
}
