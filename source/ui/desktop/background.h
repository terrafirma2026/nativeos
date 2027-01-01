// Inset in framebuffer pixels. At 75% scale adjacent logical x coordinates
// can land on the same pixel and the inner fill would erase a side.
static void network_icon(unsigned bg){
    int x=dx(1144),y=dy(878),w=dx(1160)-x,h=dy(888)-y;
    int border=px(1);
    if(border<1)border=1;
    unsigned ink=display_color(0xffbe88);
    emit_op(x,y,w,h,FILL,0,ink);
    emit_op(x+border,y+border,w-2*border,h-2*border,FILL,0,display_color(bg));

    int foot=dy(890),stem=2*border;
    emit_op(x+(w-stem)/2,y+h,stem,foot-y-h,FILL,0,ink);
    emit_op(x+w/4,foot,w-2*(w/4),border,FILL,0,ink);
}
enum { TRAY_BG=0x18172d, TRAY_INK=0xfff6ef };
static void desktop_bar(void){
    if(desk.solid)box(0,0,desktop_width,desktop_height,0x18233a);
    begin_layer();
    Bounds area=desktop_area();
    Damage monitor=desktop_primary();
    box(area.x,area.y+area.h,area.w,BAR_H,TRAY_BG);
    box(area.x,area.y+area.h,area.w,2,0x473951);
    viewport.x=monitor.x;
    viewport.y=monitor.y+monitor.h-viewport.h;
    rect(6,871,99,26,5,0x393150);
    for(int i=0;i<3;i++)box(18+i*5,885-4*i,3,6+4*i,0xffbe88);
    str(41,889,16,TRAY_INK,"Native");
    // Small launcher glyphs drawn at the intended taskbar size.
    rect(128,876,10,6,2,0xe7882f);rect(128,878,21,14,2,0xe7882f);
    box(130,880,17,3,0xffefd4);rect(128,882,21,10,2,apps[APP_FILES].color);
    rect(172,876,21,17,3,apps[APP_CONSOLE].color);rect(173,879,19,13,2,0x102340);
    stroke(177,882,180,885,1,TRAY_INK);stroke(180,885,177,888,1,TRAY_INK);
    box(182,888,6,1,0x76dfff);
    rect(216,875,21,16,3,apps[APP_MONITOR].color);rect(217,876,19,14,2,0x0d3542);
    box(225,891,3,2,apps[APP_MONITOR].color);box(221,893,11,1,apps[APP_MONITOR].color);
    int p[]={218,884,222,884,224,879,227,887,230,882,232,884,234,884};
    for(int i=0;i<12;i+=2)stroke(p[i],p[i+1],p[i+2],p[i+3],1,apps[APP_MONITOR].color);
    for(int i=-1;i<=1;i++)for(int j=-1;j<=1;j++)if(i||j)
        dot(271+i*(j?6:8),884+j*(i?6:8),2,apps[APP_SETTINGS].color);
    dot(271,884,8,apps[APP_SETTINGS].color);dot(271,884,5,TRAY_BG);dot(271,884,3,apps[APP_SETTINGS].color);
    rect(308,875,14,19,2,0x80c3eb);box(309,877,12,15,0xd3eaff);
    for(int j=0;j<3;j++)box(311,880+4*j,8,1,0x5786b5);
    if(desk.windows[APP_STORE].visible){
        rect(348,880,20,13,2,apps[APP_STORE].color);
        box(353,875,10,5,apps[APP_STORE].color);box(355,877,6,3,TRAY_BG);
    }
    for(int k=APP_ELAPSED;k<=APP_ELAPSED2;k++)if(desk.windows[k].visible){
        int x=138+k*44;
        dot(x,884,10,apps[k].color);dot(x,884,8,TRAY_BG);
        box(x-1,878,2,7,apps[k].color);box(x,883,5,2,apps[k].color);
    }
    if(desk.windows[APP_SANDBOX].visible){
        int x=138+44*APP_SANDBOX;
        rect(x-11,875,22,18,3,apps[APP_SANDBOX].color);
        box(x-9,880,18,11,TRAY_BG);box(x-5,885,10,2,apps[APP_SANDBOX].color);
    }
#ifdef NATIVE_PORTABLE
    if(area.w>=1120&&portable_live())str(526,889,15,DESK_ACCENT,HOSTED_DESKTOP?"Debug  /  RAM":"Live  /  RAM");
#endif
    for(int k=0;k<APPS;k++)if(desk.windows[k].visible)
        box(125+k*44,897,27,3,foreground()==k?DESK_ACCENT:0x706885);
}
static void desktop_tray(void){
    begin_layer();
    Damage primary=desktop_primary();
    viewport.x=primary.x+primary.w-viewport.w;
    char value[50];
    int width=desktop_area().w;
    if(width>=1300&&(desk.locks&2))str(890,889,15,DESK_ACCENT,"CAPS");
    if(width>=1300&&!(desk.locks&1))str(853,889,15,DESK_DIM,"NAV");
    if(width>=1300&&(desk.locks&4))str(945,889,15,DESK_ACCENT,"SCROLL");
    if(width>=1380&&panel.identify)str(710,889,15,DESK_ACCENT,"Identified");
    if(width>=1120&&panel.mbps)str(1034,889,15,DESK_DIM,panel.mbps==1000?"1 Gbps":"Ethernet");
    network_icon(TRAY_BG);
    ui_ip(value);
    label(1171,889,1334,15,TRAY_INK,value);
    dot(1342,884,4,panel.ssh>0?GREEN:WARM);
    label(1353,889,1445,15,TRAY_INK,panel.ssh>0?"SSH 2222":panel.phase==NET_ONLINE?"SSH off":"Offline");
    box(1446,875,1,18,0x514259);
    append_text(number(value,panel.temperature)," \260C");
    label(1462,889,1526,15,TRAY_INK,panel.temperature?value:"--");
    if(!desk.clock_off)str(1534,889,16,TRAY_INK,desk.time);
}
static void desktop_icon(int k){
    Damage p=desktop_primary();
    viewport=desktop_view;viewport.x=p.x;viewport.y=p.y;
    // Keep adjacent icons together and leave room for all nine windows,
    // including two independent timer readouts and a modal overlay.
    if(!(k&1))begin_layer();
    Bounds ib=icon_bounds(k);
    int x=ib.x+41,y=ib.y+24;
    if(desk.icon==k&&foreground()<0)box(ib.x,ib.y,ib.w,ib.h,DESK_SEL);
    char short_name[15];
    const char *title=k==APP_FILES?"Computer":k==APP_MONITOR?"Monitor":k<DESKTOP_ICONS?apps[k].name:short_name;
    if(k>=DESKTOP_ICONS){
        Item *f=folder.items+k-DESKTOP_ICONS;
        int link=!f->dir&&is_shortcut(f->name);
        unsigned len=str_count(f->name)-(link?5:0);
        copy_text(short_name,len>11?10:len+1,f->name);
        if(len>11)append_text(short_name+9,"..");
        if(f->dir){
            rect(x-15,y-12,14,7,2,0xf1962e);rect(x-15,y-9,30,21,3,0xe4862a);
            rect(x-13,y-6,26,7,2,0xfff4ce);rect(x-15,y-3,30,15,3,apps[APP_FILES].color);
        }else{
            rect(x-11,y-13,22,27,2,0xc7dffd);
            for(int i=-1;i<=1;i++)box(x-7,y+i*5,14,2,0x6897cf);
        }
        if(link){box(x-15,y+3,13,12,0xeff5fc);label(x-13,y+14,x+2,14,0x275693,"^");}
    }
    if(k==APP_FILES){
        rect(x-16,y-14,27,21,2,0xe3e8f2);
        box(x-14,y-12,23,16,0x295389);
        box(x-12,y-10,19,12,0x589fe3);
        box(x-5,y+7,5,4,0xe3e8f2);box(x-11,y+11,16,2,0xb9c8db);
        rect(x+7,y-7,10,20,1,0x91aac8);
        box(x+9,y-4,6,2,0x293856);box(x+11,y+7,3,3,GREEN);
    }
    if(k==APP_NOTEPAD){
        rect(x-11,y-13,23,28,2,0x4798d5);
        box(x-10,y-11,20,23,0xdcefff);
        for(int j=0;j<3;j++)box(x-7,y-5+j*5,14,2,0x619bc3);
        for(int j=0;j<4;j++)box(x-8+j*5,y-15,2,6,0x88b6da);
    }
    if(k==APP_CONSOLE){
        rect(x-15,y-12,30,25,4,apps[APP_CONSOLE].color);rect(x-13,y-8,26,19,2,0x102340);
        stroke(x-8,y-3,x-4,y+1,2,TRAY_INK);stroke(x-4,y+1,x-8,y+5,2,TRAY_INK);
        box(x,y+4,8,2,0x76dfff);
    }
    if(k==APP_MONITOR){
        rect(x-15,y-13,30,23,4,apps[APP_MONITOR].color);rect(x-13,y-11,26,19,2,0x0d3542);
        box(x-1,y+10,3,3,apps[APP_MONITOR].color);box(x-7,y+12,15,2,apps[APP_MONITOR].color);
        int a[]={-11,0,-7,0,-4,-6,0,4,4,-3,6,0,10,0};
        for(int i=0;i<12;i+=2)stroke(x+a[i],y+a[i+1],x+a[i+2],y+a[i+3],2,apps[APP_MONITOR].color);
    }
    if(k==APP_SETTINGS){
        for(int i=-1;i<=1;i++)for(int j=-1;j<=1;j++)if(i||j)
            dot(x+i*(j?8:11),y+j*(i?8:11),3,apps[APP_SETTINGS].color);
        dot(x,y,11,apps[APP_SETTINGS].color);dot(x,y,7,TRAY_BG);dot(x,y,4,apps[APP_SETTINGS].color);
    }
    int advance=0;
    for(const char *c=title;*c;c++)advance+=edit_advance(*c,1);
    int left=clamp_value(x-(advance*14+64)/128,ib.x,x);
    label(left+1,y+33,ib.x+83,14,0x16112e,title);
    label(left,y+32,ib.x+82,14,0xffffff,title);
}
