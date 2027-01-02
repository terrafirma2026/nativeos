static void prop(int x,int y,int end,const char *key,const char *value){
    label(x,y,x+185,17,DESK_DIM,key);label(x+198,y,end,18,FG,value);
}
static int draw_settings(Bounds b){
    char v[84];
    Bounds body=settings_body(b);
    int x=body.x,y=b.y+CONTENT_Y,end=x+body.w;
    if(!body_row)begin_layer();
    if(desk.section==SEC_ABOUT)return draw_about(b);
    if(desk.section==SEC_DEVICES)return draw_devices(b);
    if(!body_row){
        label(x,y+47,end,28,FG,sections[desk.section]);
        box(x,y+65,end-x,1,DESK_EDGE);
    }
    y=body.y;
    switch(desk.section){
    case SEC_BLUETOOTH:
        if(!draw_bluetooth(body))return 0;
        statusbar(b,"R  Scan / Stop    N  Next radio    Tab  Sections");
        return 1;
    case SEC_MOUSE:
        draw_pointer_speed(body);
        break;
    case SEC_SOUND:
        if(!draw_sound(body))return 0;
        break;
    case SEC_WIFI:
        if(!draw_wireless(body))return 0;
        append_text(number(v,wlan.count)," networks    R  Scan / Stop    Enter  Join    Tab  Sections");
        statusbar(b,v);
        return 1;
    case SEC_SYSTEM:
        prop(x,y,end,"Computer",PLATFORM_MODEL);
        prop(x,y+40,end,"Version",NATIVE_MODE(""));
        processor_name(v);prop(x,y+80,end,"Processor",v);
        append_text(decimal(v,(unsigned)((panel.ram[HISTORY-1]*100+128)/256))," MiB");
        prop(x,y+120,end,"Native RAM",v);
        capacity(v,panel.ram_free*4096,0);
        prop(x,y+160,end,"Free RAM",v);
        append_text(number(v,desk.up)," seconds");
        prop(x,y+200,end,"Uptime",v);
        break;
    case SEC_DISPLAY:
        draw_displays(body);
        if(timing.remaining){statusbar(b,display_help());return 1;}
        body=display_controls(body,1);
        break;
    case SEC_NETWORK:
        ui_ip(v);prop(x,y,end,"IPv4   /   DHCP",v);
        append_text(number(v,panel.mbps)," Mbps");
        prop(x,y+34,end,"Ethernet",panel.mbps?v:"No link");
        prop(x,y+68,end,"SSH / SFTP",panel.ssh==2?"Connected   /   2222":panel.ssh==1?"Listening   /   2222":"Offline");
        number(v,desk.rx);prop(x,y+102,end,"Received",v);
        number(v,desk.tx);prop(x,y+136,end,"Sent",v);
        number(v,desk.acks);prop(x,y+170,end,"Leases",v);
        prop(x,y+204,end,"Wi-Fi",ui_wifi_status());
        break;
    case SEC_STORAGE:
        for(int k=body_row;k<4;k++){
            if(k>=2&&!panel.drive[k])continue;
            char name[36];
            if(k<2)append_text(name,k?"EFI":"Filesystem");
            else{
                char *tag=number(append_text(name,"USB "),panel.drive[k]);
                if(panel.state[k]==3||!panel.state[k])append_text(tag,panel.state[k]?"   RW":"   RO");
            }
            if(panel.total[k]&&(k<2||panel.state[k]==0||panel.state[k]==3)){
                char *s=capacity(v,panel.available[k],k==1);
                s=capacity(append_text(s," free / "),panel.total[k],k==1);
                if(panel.available[k]<=panel.total[k]){
                    unsigned used=(unsigned)((panel.total[k]-panel.available[k])*100/panel.total[k]);
                    append_text(number(append_text(s,"   "),used),"% used");
                }
            }else append_text(v,panel.state[k]==4?"Safe to remove":"Unavailable");
            prop(x,y+k*42,end,name,v);
            if(body_pause(k+1))return 0;
        }
        break;
    case SEC_CPU:
        processor_name(v);prop(x,y,end,"Processor",v);
#ifdef NATIVE_ARM64
        append_text(number(v,arm_cpu[0].boot_mhz)," MHz");
        prop(x,y+30,end,"Core 0 boot clock",arm_cpu[0].boot_mhz?v:"Unavailable");
#else
        append_text(number(v,panel.mhz)," MHz");
        prop(x,y+30,end,"Active clock",panel.mhz?v:"--");
#endif
        if(panel.freq_limit){
            append_text(number(v,desk.last_target),frequency_unit(panel.freq_limit));
            prop(x,y+60,end,"Shared request",desk.last_target?v:"Firmware default");
        }
        append_text(number(v,panel.temperature)," \260C");
        prop(x,y+(panel.freq_limit?90:60),end,"Temperature",panel.temperature?v:"--");
        number(append_text(number(v,hw_topology()->cores)," / "),hw_topology()->count);
        prop(x,y+(panel.freq_limit?120:90),end,"Cores / threads",v);
        break;
    case SEC_USB:
        if(desk.key_test){
            prop(x,y,end,"Keyboard test","F11 to finish");
            label(x,y+50,end,18,DESK_ACCENT,*desk.held_keys?desk.held_keys:"Press any key");
            prop(x,y+110,end,"Caps Lock",desk.locks&2?"On":"Off");
            prop(x,y+150,end,"Num Lock",desk.locks&1?"On":"Off");
            prop(x,y+190,end,"Scroll Lock",desk.locks&4?"On":"Off");
            break;
        }
        static unsigned row;
        if(!body_row)row=0;
        topology_sync();
        for(unsigned i=body_row;i<hw_tree.count;i++){
            UsbInfo u=attached_usb(i);
            if(!u.port)continue;
            if((int)(row+1)*32>body.h){
                label(x,y+row*32,end,16,DESK_DIM,"See Device Manager for more devices");break;
            }
            char *p=hw_address(v,hw_pci(u.controller).address);
            p=append_text(device_port(append_text(p,"   "),u),"   /   ");
            p=append_text(p,device_usb_type(u));
            append_text(append_text(p,"   /   "),device_usb_status(u));
            label(x,y+row++*32,end,17,FG,v);
            if(body_pause(i+1))return 0;
        }
        if(!row)label(x,y,end,18,DESK_DIM,"No USB devices");
        break;
    }
    for(int i=0;i<SETTING_ACTIONS;i++){
        const SettingAction *a=settings_actions+i;
        if(!settings_visible(i))continue;
        const char *text=i==TOGGLE_CLOCK&&desk.clock_off?"Show clock":a->label;
        int active=(i==WALL_ALPINE&&!desk.solid)||(i==WALL_SOLID&&desk.solid);
        if(panel.freq_limit==100&&(i==CPU_DOWN||i==CPU_UP))text=i==CPU_UP?"+5%":"-5%";
        if(i==SCREEN_SAVER){
            char *p=append_text(v,a->label);
            if(desk.blank_minutes)append_text(number(p,desk.blank_minutes)," min");
            else append_text(p,"Off");
            text=v;active=desk.blank_minutes!=0;
        }
        paint_button(body,a->bounds,text,active);
    }
    static const char *const foot[]={"Enter  Performance",NULL,
        "Link and address update automatically","Enter  Open Files",
        "Enter  Performance",
        "F11  Toggle keyboard test",
        [SEC_MOUSE]="Left / Right  Adjust pointer speed",
        [SEC_SOUND]="O Output   I Input   Left/Right Level   M Mute   Enter Source   Space Preview"};
#if defined(NATIVE_OUTPUT) || defined(BOARD_DISPLAY_ADAPTER)
    if(settings_warning){statusbar(b,settings_warning);return 1;}
#endif
    if(desk.section==SEC_CPU&&panel.freq_limit)statusbar(b,"Left / Right  Adjust target     M  Max     Enter  Performance");
    else statusbar(b,desk.section==SEC_DISPLAY?display_help():foot[desk.section]);
    return 1;
}
