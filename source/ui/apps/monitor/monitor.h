#include "drivers/audio/control.h"
#include "performance.h"
#include "icons.h"

enum { TM_PROCESSES,TM_PERFORMANCE,TM_SERVICES,TM_DRIVERS,TM_EVENTS,TM_PAGES,
       TM_ROW=35,TM_HEAD=APP_TOP+62,TM_LIST=TM_HEAD+34 };
static const char *const task_pages[]={"Processes","Performance","Services","Drivers","Events"};
static struct {
    int page,top[TM_PAGES],details,collapsed;
    unsigned selected;
} task_view;

static void task_right(int x,int y,unsigned color,const char *s){
    int width=0;
    for(const char *p=s;*p;p++)width+=edit_advance(*p,16);
    label(x-((width+32)>>6),y,x+2,16,color,s);
}
static void task_meter(int x,int y,const char *name,char *value,uint64_t used,uint64_t total,unsigned color){
    label(x,y,x+68,15,DESK_DIM,name);
    task_right(x+140,y,FG,value);
    box(x,y+11,140,5,DESK_EDGE);
    if(used&&total)box(x,y+11,clamp_value(used*140/total,1,140),5,color);
}
static void task_sidebar(Bounds b){
    int x=b.x,y=b.y+APP_TOP,end=b.y+b.h-31;
    box(x+1,y,SIDE-1,end-y,0x151c2e);
    box(x+SIDE,y,1,end-y,DESK_EDGE);
    for(int i=0;i<TM_PAGES;i++){
        int top=y+10+i*36,active=task_view.page==i;
        if(active){
            box(x+8,top,SIDE-16,33,DESK_SEL);
            box(x+8,top+6,3,21,DESK_ACCENT);
        }
        task_glyph(x+20,top+9,i,active?DESK_ACCENT:DESK_DIM);
        label(x+47,top+22,x+SIDE-6,17,active?FG:DESK_DIM,task_pages[i]);
    }
    begin_layer();
    char v[48];
    unsigned load=0,n=hw_topology()->count;
    for(unsigned i=0;i<n;i++)load+=hw_load(i);
    append_text(number(v,n?load/n:0),"%");
    box(x+15,end-126,146,1,DESK_EDGE);
    task_meter(x+18,end-98,"CPU",v,load,n*100,GREEN);
    uint64_t ram=panel.ram[HISTORY-1];
    append_text(number(v,(ram+128)/256)," MiB");
    task_meter(x+18,end-50,"Memory",v,ram,ram+panel.ram_free,BLUE);
}
static int task_selected(void){
    if(task_view.selected)for(int i=0;i<=APPS;i++)if(tasks[i].pid==task_view.selected)return i;
    return -1;
}
// The list is in stable application order, independent of focus changes.
static int task_rows(int *rows){
    int n=0;
    rows[n++]=-1;
    if(!(task_view.collapsed&1))for(int i=0;i<APPS;i++){
        int id=i==0?APP_MONITOR:i<=APP_MONITOR?i-1:i;
        if(tasks[id].pid)rows[n++]=id;
    }
    rows[n++]=-2;
    if(!(task_view.collapsed&2))rows[n++]=APPS;
    return n;
}
static const char *task_name(int id){
    if(id==APPS)return "Native Desktop";
    if(id==APP_SANDBOX&&*sandbox_view.title)return sandbox_view.title;
    return apps[id].name;
}
// Static structures in the shared address space. They stay reserved after close.
static unsigned task_state_bytes(int id){
    switch(id){
    case APP_FILES:return sizeof browser;
    case APP_NOTEPAD:return sizeof pad;
    case APP_CONSOLE:return sizeof term;
    case APP_MONITOR:return sizeof task_view;
    case APP_SETTINGS:return sizeof manager;
    #ifdef NATIVE_TIMER_H
    case APP_SANDBOX:return sizeof sandbox;
#endif
    case APPS:return sizeof desk;
    default:return 0;
    }
}
static void task_duration(char *s,uint64_t ticks_spent){
#if defined(NATIVE_OUTPUT) || defined(NATIVE_MULTIBOOT) || defined(NATIVE_ARM64)
    uint64_t rate=hz;
#else
    uint64_t rate=1000;
#endif
    uint64_t cs=rate>=100?ticks_spent/(rate/100):0;
    s=number(s,cs/6000);*s++=':';
    if(cs%6000<1000)*s++='0';
    decimal(s,cs%6000);
}
static void process_row(int x,int y,int end,int id,int header){
    int wide=end-x>=665;
    int mem=end-(wide?105:0),cpu=mem-96,core=cpu-85;
    int state=core-(wide?157:100),pid=state-22;
    if(header){
        label(x+12,y+22,pid-44,16,DESK_DIM,"Name");
        task_right(pid,y+22,DESK_DIM,"PID");
        label(state,y+22,state+90,16,DESK_DIM,"State");
        if(wide)task_right(core,y+22,DESK_DIM,"Core");
        task_right(cpu,y+22,DESK_DIM,"CPU");
        task_right(mem,y+22,DESK_DIM,"Data");
        if(wide)task_right(end,y+22,DESK_DIM,"Time");
        return;
    }
    char v[64];
    if(id<0){
        int closed=task_view.collapsed&-id;
        int mid=y+17;
        if(closed){
            stroke(x+9,mid-5,x+14,mid,1,DESK_DIM);
            stroke(x+14,mid,x+9,mid+5,1,DESK_DIM);
        }else{
            stroke(x+6,mid-3,x+11,mid+2,1,DESK_DIM);
            stroke(x+11,mid+2,x+16,mid-3,1,DESK_DIM);
        }
        label(x+27,y+23,end,16,DESK_DIM,id==-1?"Applications":"Background processes");
        return;
    }
    const Activity *a=tasks+id;
    if(task_view.selected&&task_view.selected==a->pid){
        box(x,y,end+10-x,TM_ROW,DESK_SEL);box(x,y,3,TM_ROW,DESK_ACCENT);
    }else box(x+8,y+34,end-x,1,0x1e273b);
    static const unsigned char icons[]={1,4,0,3,2,5,0,0,2,6};
    task_icon(x+12,y+8,icons[id]);
    label(x+44,y+23,pid-54,17,FG,task_name(id));
    number(v,a->pid);task_right(pid,y+23,DESK_DIM,v);
    int hidden=id<APPS&&desk.windows[id].minimized;
    unsigned color=hidden||!a->percent100?DESK_DIM:GREEN;
    dot(state+4,y+17,3,color);
    label(state+15,y+23,state+99,16,color,hidden?"Minimised":a->percent100?"Active":"Waiting");
    if(wide)task_right(core,y+23,DESK_DIM,"0");
    if(a->percent100)box(core+10,y+4,clamp_value(a->percent100*75/10000,2,75),26,0x1b4351);
    append_text(decimal(v,a->percent100),"%");task_right(cpu,y+23,FG,v);
    unsigned size=task_state_bytes(id);
    if(size<1024)append_text(number(v,size)," B");
    else append_text(number(v,(size+512)/1024)," KiB");
    task_right(mem,y+23,FG,size?v:"--");
    if(wide){task_duration(v,a->ticks);task_right(end,y+23,DESK_DIM,v);}
}
// Only read already published counters and driver bindings. In particular,
// scrolling the device list must not initiate discovery or device I/O.
static const char *const task_events[]={
    "Input events","Dropped inputs","Frames presented","Ethernet RX","Ethernet TX",
#ifdef NATIVE_OUTPUT
    "One-shot callbacks","Timer IRQs","Ethernet IRQs","USB IRQs","Storage IRQs","Audio IRQs","Wi-Fi IRQs","Worker IRQs",
#endif
};
static uint64_t task_counter(int index){
    switch(index){
    case 0:return desk.events;
    case 1:return desk.drops;
    case 2:return desk.presents;
    case 3:return desk.rx;
    case 4:return desk.tx;
#ifdef NATIVE_OUTPUT
    case 5:return timers.fired;
    case 6:return clock_irqs;
    case 7:return ether_irqs;
    case 8:return usb_irqs;
    case 9:return nv_irqs;
    case 10:return audio_irqs;
    case 11:return wifi_irqs;
    case 12:return worker_irqs;
#endif
    default:return 0;
    }
}
static const char *const task_services[]={"Ethernet / DHCP","SSH / SFTP","Wireless","Audio","Driver management",
#if defined(NATIVE_OUTPUT) || defined(NATIVE_ARM64)
    "TCP connections","App sockets","IPv4 traffic",
#endif
};
static const char *service_status(int i,char *v){
    switch(i){
    case 0:ui_ip(v);return v;
    case 1:
#ifdef NATIVE_OUTPUT
        if(!provisioned)return "No key configured";
        if(net_host.paused)return "Stopped";
#endif
        return panel.ssh==2?"Connected":panel.ssh==1?"Listening on port 2222":"Offline";
    case 2:return ui_wifi_status();
#if defined(NATIVE_OUTPUT) || defined(NATIVE_ARM64)
    case 5:
        if(!net_host.connections)return "Offline";
        append_text(number(v,net_host.connections())," connected");return v;
    case 6:{
        char *p=append_text(number(v,net_host.listeners)," listening   /   ");
        append_text(number(p,net_host.udp)," UDP");return v;
    }
    case 7:{
        char *p=append_text(number(v,net_host.rx>>10)," KiB in   /   ");
        append_text(number(p,net_host.tx>>10)," KiB out");return v;
    }
#endif
    case 3:return sound.listening?"Recording":sound.playing?"Playing":"Idle";
    default:append_text(number(v,hw_pci_count())," " HW_BUS " devices");return v;
    }
}
static void task_info_row(int x,int y,int end,unsigned i){
    char v[80];
    const char *name,*value;
    if(task_view.page==TM_EVENTS){
        name=task_events[i];number(v,task_counter(i));value=v;
    }else if(task_view.page==TM_SERVICES){
        name=task_services[i];value=service_status(i,v);
    }else{
        const char *location=v;
        unsigned n=hw_pci_count();
        if(i<n){
            PciInfo p=hw_pci(i);
            name=p.driver?p.driver:device_pci_type(p);
            hw_address(v,p.address);
            value=device_pci_status(p.status);
        }else{
            UsbInfo u=attached_usb(i-n);
            name=u.driver?u.driver:u.port?device_usb_type(u):"USB slot";
            device_port(append_text(number(append_text(v,"#"),u.controller+1),"  "),u);
            value=!u.port?"Releasing":u.boot?"Boot protocol":device_usb_status(u);
        }
        label(x+(end-x)/2,y+23,end-140,16,DESK_DIM,location);
    }
    box(x+8,y+34,end-x,1,0x1e273b);
    label(x+12,y+23,x+(end-x)/2-5,17,FG,name);
    if(task_view.page==TM_SERVICES)label(x+(end-x)/2,y+23,end,16,BLUE,value);
    else task_right(end,y+23,BLUE,value);
}
static Scroll task_scroll(Bounds b,int *rows,int *count){
    int n;
    switch(task_view.page){
    case TM_PROCESSES:n=task_rows(rows);break;
    case TM_PERFORMANCE:return performance_scroll(b);
    case TM_SERVICES:n=sizeof task_services/sizeof *task_services;break;
    case TM_DRIVERS:topology_sync(ui_media());n=hw_tree.board+hw_tree.count;break;
    default:n=sizeof task_events/sizeof *task_events;break;
    }
    if(count)*count=n;
    return scroll_rows(b,b.y+TM_LIST,TM_ROW,(b.h-TM_LIST-32)/TM_ROW,n,task_view.top+task_view.page,0);
}
static Scroll monitor_scroll(Bounds b){
    int rows[APPS+3];
    return task_scroll(b,rows,NULL);
}
static void task_activate(int close){
    int id=task_selected();
    if(id<0||id==APPS||desk.borrowed)return;
    if(!close||app_modal(id)||desk.windows[id].minimized)nav_open(id);
    if(close&&!app_modal(id)){
        win_action(id,WIN_CLOSE);
        if(tasks[id].pid)nav_open(id);
    }
}
static void monitor_key(int k,int mods){
    if(k==HID_ESC){win_action(APP_MONITOR,WIN_CLOSE);return;}
    if(k==HID_LEFT||k==HID_RIGHT||k==HID_TAB){
        int back=k==HID_LEFT||(k==HID_TAB&&(mods&MOD_SHIFT));
        task_view.page=(task_view.page+TM_PAGES+(back?-1:1))%TM_PAGES;
        return;
    }
    int n,rows[APPS+3];
    Scroll s=task_scroll(desk.windows[APP_MONITOR].b,rows,&n);
    if(task_view.page!=TM_PROCESSES){scroll_key(s,k);return;}
    if(k==HID_DELETE||k==HID_ENTER){
        if(!(mods&KEY_REPEAT))task_activate(k==HID_DELETE);
        return;
    }
    if(k==HID_SPACE){task_view.details^=1;return;}
    int at=-1,count=0,map[APPS+1];
    for(int i=0;i<n;i++)if(rows[i]>=0){
        if(tasks[rows[i]].pid==task_view.selected)at=count;
        map[count++]=i;
    }
    if(!count)return;
    int next=row_key(k,at,s.rows,count-1);
    if(next<0)return;
    task_view.selected=tasks[rows[map[next]]].pid;
    scroll_to(s,reveal_row(s.top,map[next],s.rows));
}
static void monitor_click(Bounds b,int x,int y){
    for(int i=0;i<TM_PAGES;i++)if(hit(x,y,b.x+8,b.y+APP_TOP+10+i*36,SIDE-16,33)){
        task_view.page=i;return;
    }
    int end=b.x+b.w-24,top=b.y+APP_TOP+18;
    if(task_view.page!=TM_PROCESSES){
#ifdef NATIVE_OUTPUT
        if(!desk.borrowed&&task_view.page==TM_SERVICES&&hit(x,y,end-290,top,122,BUTTON_H))
            ssh_toggle();
#endif
        if(!desk.borrowed&&hit(x,y,end-160,top,160,BUTTON_H)){
            if(task_view.page==TM_DRIVERS)nav_open(GO_SETTINGS+SEC_DEVICES);
            if(task_view.page==TM_SERVICES)nav_open(GO_SETTINGS+SEC_NETWORK);
        }
        return;
    }
    if(hit(x,y,end-116,top,116,BUTTON_H)){task_activate(1);return;}
    if(hit(x,y,end-224,top,100,BUTTON_H)){task_view.details^=1;return;}
    int n,rows[APPS+3];
    Scroll s=task_scroll(b,rows,&n);
    if(!hit(x,y,b.x+SIDE+20,s.track.y,b.w-SIDE-44,s.track.h))return;
    int index=s.top+(y-s.track.y)/TM_ROW;
    if(index>=n)return;
    int id=rows[index];
    if(id<0){task_view.collapsed^=-id;task_view.selected=0;}
    else task_view.selected=tasks[id].pid;
}
static int draw_monitor(Bounds b){
    if(!body_row)task_sidebar(b);
    if(task_view.page==TM_PERFORMANCE){
        b.x+=SIDE;b.w-=SIDE;
        return draw_performance(b);
    }
    int count,rows[APPS+3],x=b.x+SIDE+20,end=b.x+b.w-24,top=b.y+APP_TOP+18;
    Scroll s=task_scroll(b,rows,&count);
    int selected=task_selected(),process=task_view.page==TM_PROCESSES;
    if(!body_row){
        label(x,top+24,end-230,26,FG,task_pages[task_view.page]);
        if(process){
            button(end-224,top,100,"Properties",task_view.details);
            button(end-116,top,116,"End task",selected>=0&&selected<APPS);
        }else if(task_view.page!=TM_EVENTS)
            button(end-160,top,160,task_view.page==TM_DRIVERS?"Device Manager":"Network settings",0);
#ifdef NATIVE_OUTPUT
        if(task_view.page==TM_SERVICES&&ssh_available())
            button(end-290,top,122,net_host.paused?"Start SSH":"Stop SSH",1);
#endif
        box(x,b.y+TM_HEAD,end-x,34,DESK_BAR);
        if(process)process_row(x,b.y+TM_HEAD,end-10,0,1);
        else{
            int y=b.y+TM_HEAD+22;
            label(x+12,y,x+180,16,DESK_DIM,task_view.page==TM_EVENTS?"Event":"Name");
            if(task_view.page==TM_DRIVERS)label(x+(end-10-x)/2,y,end-130,16,DESK_DIM,"Location");
            if(task_view.page==TM_SERVICES)label(x+(end-10-x)/2,y,end,16,DESK_DIM,"Status");
            else task_right(end-10,y,DESK_DIM,task_view.page==TM_EVENTS?"Count":"Status");
        }
        begin_layer();
    }
    for(int j=body_row;j<s.rows&&s.top+j<count;j++){
        int y=s.track.y+j*TM_ROW;
        if(process)process_row(x,y,end-10,rows[s.top+j],0);
        else task_info_row(x,y,end-10,s.top+j);
        if(body_pause(j+1))return 0;
    }
    scroll_draw(s);
    char v[148];
    if(process&&selected>=0&&task_view.details){
        const Activity *a=tasks+selected;
        char *p=copy_text(v,36,task_name(selected));
        p=number(append_text(p,"   /   PID "),a->pid);
        p=number(append_text(p,"   /   Calls "),a->calls);
        append_text(number(append_text(p,"   /   "),a->ticks)," handler ticks");
        statusbar(b,v);
    }else if(process){
        unsigned n=0;
        for(int i=0;i<=APPS;i++)n+=tasks[i].pid!=0;
        append_text(number(v,n)," processes    /    CPU and time measure callbacks on core 0    /    Data shows tracked state only");
        statusbar(b,v);
    }else statusbar(b,task_view.page==TM_EVENTS?"Cumulative counters since startup":
                       task_view.page==TM_SERVICES?"Services share the Native event engine":HW_BUS " and USB bindings   /   Open Device Manager for details");
    return 1;
}
