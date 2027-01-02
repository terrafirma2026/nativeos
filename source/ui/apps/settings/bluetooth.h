#include "drivers/network/bluetooth/hci.h"
// Retain the route only. A removed slot can be recycled between UI turns.
static uint64_t bt_selected;
static int bt_top;
static const Button bt_next={-228,0,112};
static UsbInfo bt_current(int next){
    topology_sync();
    UsbInfo first={0},chosen={0};
    for(unsigned i=0;i<hw_tree.count;i++){
        UsbInfo u=attached_usb(i);
        if(!u.radio)continue;
        if(!first.radio)first=u;
        if(chosen.radio){chosen=u;next=0;break;}
        if(port_key(u)==bt_selected){
            chosen=u;
            if(!next)break;
        }
    }
    if(!chosen.radio||next)chosen=first;
    uint64_t key=chosen.radio?port_key(chosen):0;
    if(key!=bt_selected){bt_selected=key;bt_top=0;}
    return chosen;
}
static Scroll bt_rows(Bounds b,BtRadio *r){
    return scroll_rows(b,b.y+76,30,clamp_value((b.h-76)/30,1,32),r?r->count:0,&bt_top,0);
}
static void bt_action(int next){
    UsbInfo u=bt_current(next);
    if(!next&&u.radio)bt_scan(u.radio);
    desk.dirty=1;
}
static void bt_click(Bounds b,int x,int y){
    if(contains(button_rect(b,scan_button),x,y))bt_action(0);
    else if(contains(button_rect(b,bt_next),x,y))bt_action(1);
}
static int draw_bluetooth(Bounds b){
    UsbInfo u=bt_current(0);
    BtRadio *r=u.radio;
    int end=b.x+b.w;
    if(!r){label(b.x,b.y+20,end,17,DESK_DIM,"No Bluetooth controller");return 1;}
    Scroll s=bt_rows(b,r);
    if(!body_row){
        char line[90];
        char *p=hw_address(line,hw_pci(u.controller).address);
        device_port(append_text(p,"   "),u);
        label(b.x,b.y+20,end-236,17,FG,line);
        paint_button(b,bt_next,"Next radio",0);
        if(!r->opcode&&(r->state==BT_READY||r->state==BT_SCANNING))
            paint_button(b,scan_button,r->state==BT_SCANNING?"Stop":"Scan",0);
        p=append_text(append_text(line,u.driver),"   /   ");
        p=append_text(p,bt_status(r));
        if(r->error)number(append_text(p,"  "),r->error);
        label(b.x,b.y+54,end,17,DESK_DIM,line);
        if(!r->count&&r->state==BT_READY)label(b.x,b.y+105,end,17,DESK_DIM,"Scan for nearby Bluetooth LE devices");
    }
    if(s.limit)end-=26;
    for(int i=body_row;i<s.rows&&s.top+i<(int)r->count;i++){
        const BtPeer *a=r->peer+s.top+i;
        char addr[20],strength[16],*p=addr;
        for(int k=5;k>=0;k--){p=hw_hex(p,a->address[k],2);if(k)*p++=':';}
        int y=b.y+96+30*i;
        char fallback[16];
        if(!*a->name){
            char *f=append_text(fallback,"LE device ");
            hw_hex(hw_hex(f,a->address[1],2),a->address[0],2);
        }
        label(b.x,y,end-268,17,FG,*a->name?a->name:fallback);
        label(end-260,y,end-82,16,DESK_DIM,addr);
        if(a->rssi!=127){
            p=strength;
            if(a->rssi<0)*p++='-';
            append_text(number(p,a->rssi<0?-a->rssi:a->rssi)," dBm");
            label(end-76,y,end,16,DESK_DIM,strength);
        }
        if(body_pause(i+1))return 0;
    }
    scroll_draw(s);return 1;
}
