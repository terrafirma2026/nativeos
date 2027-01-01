#include "drivers/network/wifi/networks.h"
static const Button scan_button={-112,0,112};
static unsigned wireless_rows(Bounds b){return clamp_value((b.h-44)/32,1,WLAN_LIMIT);}
static Scroll wireless_scroll(Bounds b){
    return scroll_rows(b,b.y+44,32,wireless_rows(b),wlan.count,&wlan.top,0);
}
static struct {char name[33],pass[64];unsigned len;} wifi_prompt;
static void wireless_cancel(void){
    volatile char *p=wifi_prompt.pass;
    for(unsigned i=0;i<64;i++)p[i]=0;
    wifi_prompt.len=0;wifi_prompt.name[0]=0;
}
static const char *wifi_error;
static void wireless_choose(void){
    if(ui_wifi_busy()||wlan.selected>=wlan.count)return;
    WlanEntry *a=wlan.list+wlan.selected;
    if(!a->rsn_len){wifi_error="Select a WPA2 Personal network";return;}
    wifi_error=NULL;
    copy_text(wifi_prompt.name,33,a->name);
}
static int wireless_key(int key,int mods){
    if(wifi_prompt.name[0]){
        if(key==HID_ESC){wireless_cancel();return 1;}
        if(mods&(MOD_CTRL|MOD_ALT|MOD_GUI))return 1;
        if(key==HID_ENTER){
            if(wifi_prompt.len<8)return 1;
            int ok=ui_wifi_join(wifi_prompt.name,wifi_prompt.pass);
            wireless_cancel();wifi_error=ok?NULL:"Cannot start WPA2 connection";
        }else if(key==HID_BACKSPACE){
            if(wifi_prompt.len)wifi_prompt.pass[--wifi_prompt.len]=0;
        }else{
            char c=hid_char(key,mods);
            if(c>=32&&c<=126&&wifi_prompt.len<63)wifi_prompt.pass[wifi_prompt.len++]=c;
        }
        return 1;
    }
    if(key==HID_ENTER||key==HID_R){
        if(mods&KEY_REPEAT)return 1;
        wifi_error=NULL;
        if(ui_wifi_busy())ui_wifi_stop();
        else if(key==HID_ENTER&&wlan.count)wireless_choose();
        else wifi_load(WIFI_UI_SCAN);
        return 1;
    }
    if(!wlan.count)return 0;
    Scroll s=wireless_scroll(settings_body(desk.windows[APP_SETTINGS].b));
    if(key==HID_HOME||key==HID_END)return 0; // Navigate Settings sections.
    int i=row_key(key,wlan.selected,s.rows,wlan.count-1);
    if(i<0)return 0;
    wlan.selected=i;
    wlan.top=reveal_row(s.top,i,s.rows);
    return 1;
}
static void wireless_click(Bounds b,int x,int y){
    if(wifi_prompt.name[0])return;
    if(contains(button_rect(b,scan_button),x,y)){wireless_key(HID_R,0);return;}
    if(!hit(x,y,b.x,b.y+44,b.w,wireless_rows(b)*32))return;
    unsigned row=wireless_scroll(b).top+(y-b.y-44)/32;
    if(row<wlan.count){wlan.selected=row;wireless_choose();}
}
static int draw_wireless(Bounds b){
    int end=b.x+b.w;
    if(wifi_prompt.name[0]){
        char mask[64]={0};
        for(unsigned i=0;i<wifi_prompt.len;i++)mask[i]='*';
        label(b.x,b.y+20,end,17,FG,wifi_prompt.name);
        label(b.x,b.y+54,end,17,FG,"WPA2 password (8-63)   Enter to join   Esc to cancel");
        label(b.x,b.y+88,end,17,FG,mask);
        return 1;
    }
    if(!body_row){
        label(b.x,b.y+20,end-120,17,FG,wifi_error?wifi_error:ui_wifi_status());
        paint_button(b,scan_button,ui_wifi_busy()?"Stop":"Scan",0);
    }
    if(!wlan.count){
        label(b.x,b.y+76,end,17,DESK_DIM,"No networks listed");return 1;
    }
    Scroll scroll=wireless_scroll(b);
    unsigned first=scroll.top;
    if(scroll.limit)end-=26;
    for(unsigned r=body_row;r<wireless_rows(b)&&first+r<wlan.count;r++){
        unsigned i=first+r;
        WlanEntry *a=wlan.list+i;
        int y=b.y+44+32*r;
        if(i==wlan.selected)box(b.x,y,end-b.x,30,DESK_SEL);
        label(b.x+8,y+21,end-188,17,FG,a->name);
        char channel[24];
        number(append_text(channel,"Ch "),a->channel);
        label(end-176,y+21,end-98,16,DESK_DIM,channel);
        label(end-92,y+21,end,16,DESK_DIM,a->privacy?"Protected":"Open");
        if(body_pause(r+1))return 0;
    }
    scroll_draw(scroll);
    return 1;
}
