// Normalize only the populated samples, with a minimum 128 KiB range.
// Feed RAM into the same plot path as the visible CPU traces.
static void memory_trace(const Panel *p,uint8_t *data){
    unsigned first=HISTORY-p->points;
    uint64_t lo=p->ram[HISTORY-1],hi=lo;
    for(unsigned i=first;i<HISTORY;i++){
        if(p->ram[i]<lo)lo=p->ram[i];
        if(p->ram[i]>hi)hi=p->ram[i];
    }
    uint64_t pad=hi-lo<30?(33-(hi-lo))/2:(hi-lo)/6+1;
    lo=lo>pad?lo-pad:0;hi+=pad;
    for(unsigned i=first;i<HISTORY;i++)data[i]=(unsigned)((p->ram[i]-lo)*100/(hi-lo));
}
static int monitor_first;
static Scroll performance_scroll(Bounds b){
    int step=(b.h-152-MENU_BAR_H)/MONITOR_ROWS;
    return scroll_rows(b,b.y+APP_TOP+42,step,MONITOR_CORES,hw_topology()->count,&monitor_first,0);
}
static int draw_performance(Bounds b){
    Scroll scroll=performance_scroll(b);
    int x=b.x+30,y=b.y+APP_TOP+42,w=b.w-60;
    char v[56];
    if(!body_row){
        label(x,y,x+290,25,FG,"Performance");
        // Keep changing values out of the window and fixed grid layers.
        begin_layer();
        append_text(decimal(v,(panel.mhz+5)/10)," GHz");
        label(x+w-260,y,x+w-130,22,BLUE,panel.mhz?v:"--");
        append_text(number(v,panel.temperature)," \260C");
        label(x+w-110,y,x+w,22,WARM,panel.temperature?v:"--");
    }
    int step=(b.h-152-MENU_BAR_H)/MONITOR_ROWS;
    uint8_t ram[HISTORY];
    for(int k=body_row;k<MONITOR_ROWS;k++){
        unsigned cpu=scroll.top+k;
        if(k!=MONITOR_CORES&&cpu>=hw_topology()->count)continue;
        begin_layer();
        int bottom=y+step*(k+1);
        if(k==MONITOR_CORES)append_text(v,"RAM");
        else number(append_text(v,"CPU "),cpu);
        label(x,bottom-25,x+90,18,FG,v);
        int span=w-218;
        int base=x+115;
        int height=clamp_value(step-17,22,100);
        static const unsigned series[]={0xffaf3c,0x79b5ff,0x43ddba,0xb8a0ff,0xf482ab};
        _Static_assert(sizeof series/sizeof *series==MONITOR_ROWS,"one color per trace");
        unsigned c=series[k];
        box(base,bottom-height,span,height+1,0x0a1221);
        for(int j=1;j<6;j++)box(base+span*j/6,bottom-height,1,height,0x1d2b40);
        box(base,bottom-height/2,span,1,0x1d2b40);
        begin_layer();
        if((k==MONITOR_CORES||panel.job[cpu]!=4)&&panel.points){
            if(k==MONITOR_CORES)memory_trace(&panel,ram);
            const uint8_t *data=k==MONITOR_CORES?ram:panel.trace[cpu];
            int left=dx(base),extent=dx(base+span)-left;
            viewport=(Damage){left,0,extent*1600/(SAMPLES-1),desktop_view.h};
            plot(0,bottom,HISTORY-panel.points,HISTORY-1,data,height,c,0x193045);
            viewport=desktop_view;
            if(k==MONITOR_CORES)append_text(decimal(v,(unsigned)((panel.ram[HISTORY-1]*100+128)/256))," MiB");
            else append_text(number(v,data[HISTORY-1]),"%");
        }else append_text(v,"Offline");
        begin_layer();
        label(base+span+13,bottom-20,x+w,k==MONITOR_CORES?16:20,c,v);
        if(body_pause(k+1))return 0;
    }
    append_text(capacity(append_text(v,"Last 12 s   /   RAM auto scale   /   "),panel.ram_free*4096,0)," free");
    scroll_draw(scroll);
    statusbar(b,v);
    return 1;
}
