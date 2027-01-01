// Text is stored once. Reflow caches only short ranges into this document.
enum { ABOUT_BODY,ABOUT_HEADING,ABOUT_QUOTE,ABOUT_ITEM,ABOUT_SIGNATURE };
typedef struct {unsigned char style;const char *text;} AboutBlock;
static const AboutBlock manifesto[]={
    {ABOUT_HEADING,"The hardware was never the problem."},
    {ABOUT_BODY,"For decades, we have been sold the idea that computers need to become faster, more powerful and more expensive to keep up with modern software."},
    {ABOUT_BODY,"Yet every year, processors become faster, memory capacities increase, storage becomes quicker, and somehow, we are still waiting for applications to open."},
    {ABOUT_QUOTE,"Where did all that performance go?"},
    {ABOUT_BODY,"Modern operating systems have accumulated decades of abstraction, compatibility layers, background services, frameworks and unnecessary complexity. Every additional layer consumes resources that could otherwise be available to the user."},
    {ABOUT_BODY,"Microsoft, Apple, Samsung and even the Linux ecosystem have helped normalise an extraordinary amount of software overhead."},
    {ABOUT_BODY,"We have been conditioned to accept it."},
    {ABOUT_QUOTE,"Native questions that assumption."},
    {ABOUT_HEADING,"What happens when you remove the overhead?"},
    {ABOUT_BODY,"Native runs directly on the hardware. No operating system kernel. No virtual machines. No background services competing for execution time."},
    {ABOUT_BODY,"The processor, memory, storage, networking and display are controlled directly by purpose-built software."},
    {ABOUT_ITEM,"Real-time desktop rendering."},
    {ABOUT_ITEM,"Applications designed to open within a single display refresh."},
    {ABOUT_ITEM,"Nanosecond-resolution timing."},
    {ABOUT_ITEM,"Direct hardware interrupts and DMA."},
    {ABOUT_ITEM,"Independent 64-bit multicore execution."},
    {ABOUT_ITEM,"Hardware-accelerated SIMD computation."},
    {ABOUT_ITEM,"A complete graphical desktop consuming under 18 MiB of RAM."},
    {ABOUT_BODY,"All running on a processor released in 2015."},
    {ABOUT_HEADING,"The performance was always there."},
    {ABOUT_BODY,"The industry continues to sell faster hardware to compensate for increasingly demanding software."},
    {ABOUT_BODY,"Native explores what is possible when software is engineered around efficiency, simplicity and direct hardware access."},
    {ABOUT_QUOTE,"Every byte has a purpose. Every instruction has a cost. Every unnecessary delay is an engineering problem."},
    {ABOUT_BODY,"Perhaps the computer you already own is considerably more powerful than you have been led to believe."},
    {ABOUT_HEADING,"Perhaps you never needed the upgrade."},
    {ABOUT_SIGNATURE,"NATIVE " NATIVE_VERSION "    /    Bare Metal Computing"},
    {ABOUT_QUOTE,"Your hardware. Your performance. Your control."}
};
enum { ABOUT_BLOCKS=sizeof manifesto/sizeof *manifesto,ABOUT_PITCH=27 };
typedef struct {uint16_t start;uint8_t block,length;} AboutLine;
static struct {
    AboutLine line[160];
    int width,count,offset;
    unsigned long long next;
} about;
static const Button about_play={-148,CONTENT_Y+20,124};
static int about_size(int style){
    return style==ABOUT_HEADING?23:style==ABOUT_BODY||style==ABOUT_ITEM?18:19;
}
static void about_wrap(int width){
    if(about.width==width)return;
    AboutLine anchor=about.line[about.offset];
    if(about.count&&!anchor.length&&about.offset+1<about.count)anchor=about.line[about.offset+1];
    about.width=width;about.count=about.offset=0;
    Damage old=viewport;viewport=desktop_view;
    for(int k=0;k<ABOUT_BLOCKS;k++){
        int style=manifesto[k].style,em=px(about_size(style));
        const char *text=manifesto[k].text;
        int limit=(dx(width-(style==ABOUT_ITEM?22:0))-dx(0)-3)*64;
        if(k&&style!=ABOUT_SIGNATURE&&!(style==ABOUT_ITEM&&manifesto[k-1].style==ABOUT_ITEM)){
            if(about.count==160)break;
            about.line[about.count++]=(AboutLine){0};
        }
        for(int start=0;text[start]&&about.count<160;){
            int end=start,space=start,sum=0;
            while(text[end]&&end-start<159){
                int advance=edit_advance(text[end],em);
                if(text[end]==' ')space=end;
                if(sum+advance>limit&&end>start)break;
                sum+=advance;end++;
            }
            if(text[end]&&space>start)end=space;
            if(k==anchor.block&&start<=anchor.start)about.offset=about.count;
            about.line[about.count++]=(AboutLine){start,k,end-start};
            start=end;
            while(text[start]==' ')start++;
        }
    }
    viewport=old;
}
static Scroll about_scroll(Bounds b){
    int width=clamp_value(b.w-SIDE-64,1,782);
    about_wrap(width);
    int y=CONTENT_Y+80,rows=clamp_value((b.h-y-40)/ABOUT_PITCH,1,160);
    Scroll s=scroll_rows(b,b.y+y,ABOUT_PITCH,rows,about.count,&about.offset,0);
    s.auto_deadline=&about.next;
    if(s.top==s.limit)about.next=0;
    return s;
}
static void about_toggle(Bounds b){
    Scroll s=about_scroll(b);
    if(about.next||!s.limit){about.next=0;return;}
    if(s.top==s.limit)scroll_to(s,0);
    about.next=ui_ms()+2600;
}
static void about_tick(void){
    if(!about.next)return;
    if(foreground()!=APP_SETTINGS||desk.section!=SEC_ABOUT||desk.menu||desk.drag){
        about.next=0;desk.dirty=1;return;
    }
    unsigned long long now=ui_ms();
    if(now<about.next)return;
    Scroll s=about_scroll(desk.windows[APP_SETTINGS].b);
    scroll_to(s,s.top+1);
    about.next=about.offset<s.limit?now+(about.line[about.offset].length?2600:700):0;
    desk.dirty=1;
}
static int draw_about(Bounds b){
    Scroll s=about_scroll(b);
    int x=b.x+SIDE+26,end=x+about.width;
    if(!body_row){
        label(x,b.y+CONTENT_Y+46,b.x+b.w-155,27,FG,"About Native " NATIVE_VERSION);
        if(s.limit)paint_button(b,about_play,about.next?"Pause":"Auto-scroll",about.next!=0);
        box(x,b.y+CONTENT_Y+63,b.w-SIDE-50,1,DESK_EDGE);
    }
    for(int j=body_row;j<s.rows&&j+s.top<about.count;j++){
        AboutLine l=about.line[j+s.top];
        if(!l.length)continue;
        AboutBlock block=manifesto[l.block];
        int style=block.style,y=s.track.y+j*ABOUT_PITCH+21;
        char text[160];copy_text(text,l.length+1,block.text+l.start);
        if(style==ABOUT_ITEM&&!l.start)box(x+2,y-9,6,6,DESK_ACCENT);
        unsigned ink=style==ABOUT_HEADING?DESK_ACCENT:style==ABOUT_SIGNATURE?DESK_DIM:
                     style==ABOUT_QUOTE?BLUE:FG;
        label(x+(style==ABOUT_ITEM?22:0),y,end,about_size(style),ink,text);
        if(body_pause(j+1))return 0;
    }
    scroll_draw(s);
    statusbar(b,!s.limit?"Bare Metal Computing":about.next?
        "Space  Pause     /     Scroll manually to stop":
        "Space  Auto-scroll     /     PgUp and PgDn     /     Home and End     /     Tab  Sections");
    return 1;
}
