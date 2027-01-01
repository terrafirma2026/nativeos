// Verify the live desktop path, including pitched output and incremental updates.
static unsigned pending,interrupts;
#define DISPLAY_DUE() pending
#define DISPLAY_WAKE() (++interrupts)
#include "desktop_fixture.h"
static void panel_draw(const Panel *p){
    panel=*p;desktop_draw();assert(panel_valid);
}
// Independent point oracle for the original 360-column weighted interpolation.
static void check_plot(void){
    _Static_assert(PLOTS==5&&SAMPLES==361,"retained Monitor capacity");
    uint8_t samples[HISTORY];
    for(int i=0;i<HISTORY;i++)samples[i]=i%4<2?100:(i*37)%101;
    viewport=(Damage){0,0,1600,900};
    for(int first=0;first<HISTORY;first++)for(int h=22;h<=100;h++){
        begin_frame();
        plot(0,140,first,60,samples,h,0,0);
        const Plot *p=recording->plots;
        assert(recording->used==1&&p->first==first*6&&p->last==360);
        int peak=0;
        for(int i=p->first;i<=360;i++){
            int a=i*60/360,t=i*60%360,b=a==60?a:a+1;
            int value=(samples[a]*(360-t)+samples[b]*t)*h/36000;
            assert(p->height[i]==value);
            if(value>peak)peak=value;
        }
        assert(recording->ops[0].y==139-peak&&recording->ops[0].h==peak+3);
    }
    begin_frame();
    for(int i=0;i<PLOTS;i++)plot(0,140,0,HISTORY-1,samples,100,0,0);
    assert(!recording->failed&&recording->nplots==PLOTS);
    plot(0,140,0,HISTORY-1,samples,100,0,0);
    assert(recording->failed&&recording->nplots==PLOTS);
    begin_frame();
    plot(0,140,0,HISTORY,samples,100,0,0);
    assert(recording->failed&&!recording->nplots);
}
// Check the actual framebuffer, with the tray anchored to the bottom right.
// Test the middle of each edge independently of the corner treatment.
static void check_network_icon(void){
    int x=screen.width-desktop_view.w,y=screen.height-desktop_view.h;
    int left=x+1144*desktop_view.w/1600,right=x+1160*desktop_view.w/1600-1;
    int top=y+878*desktop_view.h/900,bottom=y+888*desktop_view.h/900-1;
    uint32_t ink=display_color(0xffbe88);
    for(int j=top+1;j<bottom;j++){
        assert(screen.pixels[j*screen.pitch+left]==ink);
        assert(screen.pixels[j*screen.pitch+right]==ink);
    }
    for(int i=left+1;i<right;i++){
        assert(screen.pixels[top*screen.pitch+i]==ink);
        assert(screen.pixels[bottom*screen.pitch+i]==ink);
    }
    assert(screen.pixels[((top+bottom)/2)*screen.pitch+(left+right)/2]==display_color(0x18172d));
}
static void render(unsigned w,unsigned h,int output){
    unsigned stride=w+7;
    uint32_t *buf=calloc(stride*h,4);assert(buf);
    screen=(Display){buf,w,h,stride,screen.red_first};
    uint32_t *ram=malloc(canvas_bytes());assert(ram);
    canvas_init(ram);panel_valid=0;writes=0;
    if(w==640)check_plot();
    Panel p={.phase=NET_ONLINE,.ssh=1,.ip=0xc0a801df,.mbps=1000,.mhz=2800,.temperature=42,
        .total={21462253568ULL,268419072},.available={21462056960ULL,195517440}};
    p.ram_free=4122326;
    p.drive[2]=1;p.state[2]=3;p.total[2]=476452ULL<<20;p.available[2]=461829ULL<<20;
    for(unsigned i=0;i<HISTORY;i++)p.ram[i]=6552+(i>=15?32:0)+(i>=30&&i<49?8:0);
    // Illustrative history for the host-only preview and redraw test.
    p.points=HISTORY;p.job[1]=1;p.job[2]=2;
    for(unsigned i=0;i<HISTORY;i++){
        p.trace[0][i]=3+(i*13%5)+(i%11==5?26:i%11==6?10:0)+(i==33?55:0);
        p.trace[1][i]=(i>9&&i<24)||i>31?100:0;
        p.trace[2][i]=(i>4&&i<10)||(i>23&&i<29)||i>48?100:0;
        p.trace[3][i]=(i>17&&i<23)||(i>39&&i<45)?100:0;
    }
    memset(&desk,0,sizeof desk);memset(&term,0,sizeof term);
    task_view.page=TM_PERFORMANCE;
    desktop_start();nav_open(APP_MONITOR);
    panel_draw(&p);
    assert(writes==(uint64_t)w*h);
    check_network_icon();
    writes=0;panel_draw(&p);assert(!writes);
    if(output==2){
        p.phase=NET_LINK;p.ssh=0;p.ip=p.mbps=0;
        panel_draw(&p);
    }
    if(output){
        printf("P6\n%u %u\n255\n",w,h);
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
            uint32_t rgb=buf[y*stride+x];
            putchar(rgb>>16);putchar(rgb>>8);putchar(rgb);
        }
    }
    uint32_t *old=malloc(stride*h*4);assert(old);
    memcpy(old,buf,stride*h*4);
    // The taskbar reflects link state. Chart pixels stay unchanged.
    Panel original=p;
    for(int phase=NET_START;phase<=NET_ABSENT;phase++){
        p.phase=(NetPhase)phase;p.ssh=0;
        p.ip=phase==NET_ONLINE?original.ip:0;
        p.mbps=phase>=NET_OFFER&&phase<=NET_ONLINE?1000:0;
        panel_draw(&p);
        check_network_icon();
        assert(!memcmp(buf,old,stride*(h-40)*4));
        uint32_t *saved=malloc(stride*h*4);assert(saved);
        memcpy(saved,buf,stride*h*4);panel_valid=0;panel_draw(&p);
        assert(!memcmp(saved,buf,stride*h*4));free(saved);
    }
    p=original;panel_draw(&p);
    p.pointer=1;p.mx=w-1;p.my=h-1;panel_draw(&p);
    p.mx=0;p.my=0;p.buttons=1;panel_draw(&p);
    p.pointer=0;p.buttons=0;panel_draw(&p);
    assert(!memcmp(buf,old,stride*h*4));writes=0;
    // Change only a chart. The total number of writes must equal exactly
    // the number of changed pixels. A clear followed by a redraw fails.
    p.trace[0][60]=87;
    panel_draw(&p);
    uint64_t changed=0;
    for(unsigned j=0;j<stride*h;j++)changed+=old[j]!=buf[j];
    assert(writes==changed&&changed&&changed<w*h/40);
    // An empty readout must not invalidate the entire window.
    unsigned layers=recording->nlayers;
    p.mhz=0;panel_draw(&p);
    // Matching row heights coalesce the old and new bounds into one region.
    assert(frame_work.count==1||frame_work.count==2);
    memcpy(old,buf,stride*h*4);
    for(unsigned i=0;i<frame_work.count;i++)assert(surface->dirty[i].w<desktop_view.w/4);
    panel_valid=0;panel_draw(&p);
    assert(!memcmp(old,buf,stride*h*4));free(old);
    p.temperature=0;p.points=0;panel_draw(&p);
    assert(!recording->nplots&&recording->nlayers==layers);
    p.job[1]=4;p.job[2]=3;p.trace[0][60]=99;p.points=20;
    p.temperature=100;p.ssh=2;p.identify=1;p.mhz=799;p.ip=0xffffffff;
    p.available[1]=p.total[1]=0;
    panel_draw(&p);
    assert(recording->nplots==4&&recording->nlayers==layers);
    uint32_t *snapshot=malloc(stride*h*4);assert(snapshot);
    memcpy(snapshot,buf,stride*h*4);
    panel_valid=0;panel_draw(&p);
    assert(!memcmp(snapshot,buf,stride*h*4));
    for(unsigned y=0;y<h;y++)for(unsigned x=w;x<stride;x++)assert(!buf[y*stride+x]);
    p.drive[2]=17;p.state[2]=1;p.total[2]=0;
    p.drive[3]=2;p.total[3]=500000000000ULL;p.available[3]=123400000000ULL;
    p.ram[60]=12000;panel_draw(&p);
    p.drive[2]=p.drive[3]=0;p.points=1;panel_draw(&p);
    memcpy(snapshot,buf,stride*h*4);panel_valid=0;panel_draw(&p);
    assert(!memcmp(snapshot,buf,stride*h*4));
    // Force a dispatch at every preparation step and every strip. The
    // frame must still commit exactly once and match a continuous redraw.
    if(w==640){
        int before=desk.presents;
        memset(buf,0,stride*h*4);
        panel_valid=0;live_frames=1;pending=1;writes=0;
        desktop_draw();
        assert(desk.pending&&desk.frame==FRAME_BAR&&!writes);
        desktop_media();
        pending=0;
        unsigned stages=0,turns=0;
        while(desk.frame){
            stages|=1u<<desk.frame;
            assert(++turns<5000&&desk.presents==before);
            desktop_resume();
        }
        assert(stages==(2u<<FRAME_PIXELS)-2);
        assert(desk.pending&&desk.media);
        desk.media=0;
        assert(desk.presents==before+1&&writes==(uint64_t)w*h);
        assert(!memcmp(snapshot,buf,stride*h*4));
        // A file action returns after borrowed I/O recorded the Monitor
        // caption. The next queued action moves Console into that slot.
        desk.dispatching=1;paint_charts=1;writes=0;
        for(int i=0;i<32&&desk.frame!=FRAME_BODY;i++)desktop_progress();
        assert(desk.frame==FRAME_BODY&&desk.order[frame_item]==APP_MONITOR&&!writes);
        desktop_key(HID_F3,0);dispatch_input();
        assert(foreground()==APP_CONSOLE&&!desk.frame&&desk.dirty&&!writes);
        desktop_draw();
        for(int i=0;i<32&&desk.frame!=FRAME_PIXELS;i++)desktop_progress();
        // Once even a single strip has been submitted, never discard it.
        desktop_reclaim();
        assert(desk.frame==FRAME_PIXELS);
        desk.dispatching=0;live_frames=0;desktop_resume();
        assert(!desk.frame&&desk.presents==before+2);
        memcpy(snapshot,buf,stride*h*4);
        panel_valid=0;desktop_draw();
        assert(!memcmp(snapshot,buf,stride*h*4));
        live_frames=1;
        desktop_draw();
        assert(desk.frame==FRAME_TRAY);
        desktop_quiesce();
        assert(!desk.frame&&!desktop_progress());
        live_frames=0;
    }
    note("Restarting");
    free(snapshot);free(buf);free(ram);
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--offline")){render(1920,1080,2);return 0;}
    if(argc==2&&!strcmp(argv[1],"--preview")){render(1920,1080,1);return 0;}
    render(640,360,0);render(1024,768,0);render(1920,1080,0);
    screen.red_first=1;render(1366,768,0);render(3840,2160,0);render(5120,2880,0);
    puts("PASS Ethernet icon edges across link states and framebuffer formats");
    puts("PASS: stride, bounds, redraw equivalence, exactly one write per changed pixel");
}
