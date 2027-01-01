#include "inference.h"
// Hold an unrelated allocation across the copy report, as hot-plug can do.
static UINT64 vm_other_page;
static void vm_copy_yield(void){
    if(!vm_other_page)vm_other_page=pages_get(1,0);
    benchmark_turn();
}
// Hot-plug fixtures keep control over the desktop but run the same
// controller tasks and deadlines as the normal engine.
static void vm_usb_service(void){
    if(io_live()){Engine e={ticks(),0};io_advance(&e);}
    usb_service();
}
static UINT64 vm_usb_delay(UINT64 now,UINT64 delay){
    delay=usb_window(now,delay,0);
    return io_live()?io_window(now,delay):delay;
}
// Instrumented VM build only. Never run these writes against real disks.
volatile UINT32 vm_nest;
// Test the actual variable adapter with a deliberately slow EFI callback.
// Only the VM image replaces Native's local RT pointer. OVMF remains intact.
static EFI_STATUS EFIAPI vm_slow_read(CHAR16 *name,EFI_GUID *guid,UINT32 *attr,
                                      UINTN *size,VOID *data){
    (void)name;(void)guid;(void)attr;(void)size;(void)data;
    if(!interrupts_enabled())stop("VM masked runtime IRQs");
    // No HLT or explicit yield here. The timer must preempt foreground code.
    UINT64 before=clock_irqs,start=ticks();
    if(!wake_in_ms(3))stop("VM foreground timer request");
    while(clock_irqs==before&&ticks()-start<hz/10)__asm__ volatile("pause");
    if(!wake_cancel()||clock_irqs==before)stop("VM busy timer");
    // The self IPI enters the same handler as a physical Ethernet MSI.
    // A higher-priority timer must nest before the device sends its EOI.
    UINT64 active=foreground_irqs;
    before=ether_irqs;
    vm_nest=1;
    start=ordered_time();clock_until(start,start+ticks_ms(5));
    if(wide_apic)apic_write(0x3f0,VECTOR_ETHER);
    else apic_write(0x300,(1u<<18)|VECTOR_ETHER);
    start=ticks();
    while(ether_irqs==before&&ticks()-start<hz/10)__asm__ volatile("pause");
    clock_disarm();
    if(ether_irqs==before||vm_nest!=2||foreground_irqs==active)stop("VM nested timer");
    vm_nest=0;
    // Simulate firmware that changes IF on return. Native must restore
    // the caller before the command checkpoint can service other work.
    __asm__ volatile("cli":::"memory");
    return EFI_NOT_FOUND;
}
static void vm_irq_check(void){
    if(!clock_ready||!interrupts_enabled())stop("VM foreground IRQs disabled");
    // Real IDT gates with synthetic device registers. Each CPU sees only
    // its own sources, even when both use the same vector number.
    static volatile UINT32 cause=1,mask=1,iman=2,worker_iman=3;
    static volatile UINT64 events,usb,remote;
    static IntxSource a={.owner=&intx_bsp,.status=&cause,.mask=&mask,.events=&events,.active=1};
    static IntxSource b={.owner=&intx_bsp,.next=&a,.status=&iman,.mask=&iman,.events=&usb,.active=1};
    static IntxSource c={.status=&worker_iman,.mask=&worker_iman,.events=&remote,.active=1};
    if(intx_bsp||!worker_online(1))stop("VM INTx setup");
    intx_bsp=&b;
    __asm__ volatile("int %0"::"i"(VECTOR_INTX):"memory");
    if(events!=1||!device_pending||mask||usb||iman!=2)stop("VM INTx source isolation");
    mask=1;iman=3;
    __asm__ volatile("int %0"::"i"(VECTOR_INTX):"memory");
    if(events!=2||usb!=1||mask||iman)stop("VM simultaneous INTx");
    volatile UINT32 *ap=speed_pages[0];
    IntxSource **head=(IntxSource **)(ap+AP_INTX_HEAD/4);
    UINT32 before=ap[AP_QUEUE_IRQ/4];
    __atomic_store_n(head,&c,__ATOMIC_RELEASE);
    mask=1;
    if(!speed_ipi(ap[AP_ID/4],VECTOR_INTX))stop("VM INTx IPI");
    UINT64 end=ticks()+hz;
    while(ap[AP_QUEUE_IRQ/4]==before&&tick_before(ticks(),end))__asm__ volatile("pause");
    if(remote!=1||worker_iman||events!=2||!mask||ap[AP_QUEUE_IRQ/4]==before)
        stop("VM INTx owner wake");
    __atomic_store_n(head,NULL,__ATOMIC_RELEASE);
    intx_bsp=NULL;
    __asm__ volatile("int %0"::"i"(VECTOR_INTX):"memory");
    if(events!=2)stop("VM stale INTx");
    // Exercise OVMF's runtime boundary without writing a boot variable.
    EFI_TIME t;
    UINT8 order[128];UINT32 attr;
    if(!wall_calendar(ticks(),&t)||lab_boot_read(0,0,order,sizeof order,&attr)<2||
       !interrupts_enabled())stop("VM runtime clock or boot variables");
    EFI_RUNTIME_SERVICES *saved=RT,fixture={.GetVariable=vm_slow_read};
    RT=&fixture;
    int n=lab_boot_read(1,0,order,sizeof order,&attr);
    RT=saved;
    if(n!=-1||!interrupts_enabled())stop("VM firmware IRQ restore");
    if(!device_pending||clock_wait(ticks(),hz/10)||device_pending||!interrupts_enabled())
        stop("VM pending IRQ ignored");
    // A device can also wake this pass. Its latch and the measurement
    // state must be ready for the next wait.
    if(!clock_wait(ticks(),hz/500)||!interrupts_enabled()||irq_scope.wait)
        stop("VM active wait");
}
static unsigned vm_fired;
static void vm_timeout(NativeTimer *t,uint64_t late){
    if(!interrupts_enabled()||tick_before(ordered_time(),t->due+late)||late>hz)
        stop("VM early or masked callback");
    vm_fired++;
}
static void vm_timer_check(void){
    NativeTimer alarm={.fire=vm_timeout},cancelled={.fire=vm_timeout};
    UINT64 prior=idle_waits;
    if(!timer_after_ns(10,&alarm)||vm_fired)stop("VM timer ran inline");
    engine_wait(0,0);
    engine_dispatch();
    if(vm_fired!=1||idle_waits!=prior)stop("VM expired timer waited");

    // An unrelated device IRQ must leave a future wake intact.
    if(!timer_after_ms(20,&alarm)||!timer_after_us(500,&cancelled)||
       !timer_cancel(&cancelled))stop("VM timer set or cancel");
    UINT64 goal=alarm.due,before=ether_irqs;
    if(wide_apic)apic_write(0x3f0,VECTOR_ETHER);
    else apic_write(0x300,(1u<<18)|VECTOR_ETHER);
    while(ether_irqs==before&&tick_before(ticks(),goal))__asm__ volatile("pause");
    if(ether_irqs==before||alarm.due!=goal||vm_fired!=1)stop("VM early IRQ changed timer");
    do{
        engine_dispatch();
        if(vm_fired==2)break;
        engine_wait(goal,0);
    }while(tick_before(ticks(),goal+hz/2));
    if(vm_fired!=2||tick_before(ordered_time(),goal)||timer_cancel(&alarm))
        stop("VM timer completion");
}
static int vm_ratio(unsigned ratio){
    UINT32 state[4]={ratio*100};
    UINT64 until=0;
    if(!speed_post(ratio))return 0;
    int rc;
    while((rc=lab_speed_ack(state,&until))==2){
        engine_dispatch();engine_wait(0,0);
    }
    timer_cancel(&command_wake);
    return rc==1&&state[2]==VM_CPUS;
}
static int vm_core(unsigned k,unsigned op,uint64_t *v){
    uint64_t ticket[2]={0};
    int rc;
    while((rc=lab_core(k,op,v,ticket))==2){
        engine_dispatch();
        engine_wait(0,0);
    }
    timer_cancel(&command_wake);
    return rc;
}
static void vm_async_read(void){
    UINT32 ticket=nv_begin(READ_SECTOR,nv.vol.disk.first,1,NULL);
    if(!ticket||nv_begin(READ_SECTOR,nv.vol.disk.first,1,NULL))
        stop("VM NVMe slot busy");
    // Yield to independent work after submission, before observing completion.
    for(;;){
        engine_dispatch();
        UINT64 now=ticks();
        Engine e={now,engine_delay(now,0,0)};
        int rc=nv_step(&ticket,&e);
        if(rc==IO_DONE)break;
        if(rc!=IO_PENDING)stop("VM NVMe async read");
        engine_idle(now,e.delay,0);
    }
    if(channel_busy(&nv_io.lease)||u16le(nv.dma->data+510)!=0xaa55)
        stop("VM NVMe async data");
}
// Exercise the release stack switch while a live caller owns a buffer.
static unsigned vm_gate,vm_transport_steps;
static void vm_release(NativeTimer *self,uint64_t late){
    (void)self;
    if(!pending_io||!interrupts_enabled()||late>hz/2)stop("VM timer during IO");
    vm_gate++;
}
static UINT64 vm_pump(void *ctx){
    if(!pending_io||ctx!=((ProbeWait *)pending_io->ctx)->ctx)stop("VM transport owner");
    vm_transport_steps++;
    return 1000;
}
static int vm_probe(void *ctx){
    volatile UINT64 mark=0;
    UINT64 *cookie=ctx;
    if(*cookie!=0xfedcba9876543210ULL)stop("VM IO stack changed");
    if(pending_io&&((UINTN)&mark<(UINTN)io_guard||
       (UINTN)&mark>=(UINTN)io_guard+IO_STACK_PAGES*4096))stop("VM IO stack");
    return vm_gate?IO_DONE:IO_PENDING;
}
static void vm_suspend_check(void){
    UINT64 calls=suspended_io,cookie=0xfedcba9876543210ULL;
    NativeTimer release={.fire=vm_release};
    vm_gate=1;
    if(io_probe(vm_probe,&cookie,NULL,0,1)!=IO_DONE||suspended_io!=calls)
        stop("VM inline IO");
    vm_gate=0;
    UINT32 saved=nic_key;
    nic_key=1;ring->r[rd].flags=OWN;
    lab_transport(vm_pump,&cookie);
    timer_after_ms(5,&release);
    int rc=io_probe(vm_probe,&cookie,&nv,ticks()+hz,hz);
    lab_transport(NULL,NULL);nic_key=saved;
    if(rc!=IO_DONE||!vm_transport_steps||vm_gate!=1||pending_io||suspended_io!=calls+1||
       cookie!=0xfedcba9876543210ULL||timer_cancel(&release))stop("VM IO continuation");
    vm_gate=0;
    if(io_probe(vm_probe,&cookie,NULL,ticks()+ticks_ms(2),hz)!=IO_TIMEOUT||
       pending_io||suspended_io!=calls+2)stop("VM IO timeout");
}
// Hold a real NVMe ticket until a physical HID report has traversed the
// emulated xHC, the input queue and the renderer on the service stack.
// Deferring consumption emulates a slow completion without touching DMA.
typedef struct { UINT32 id; int menu; UINT64 until; } VmDeskRead;
static int vm_desktop_read(void *ctx,Engine *e){
    VmDeskRead *r=ctx;
    if(!channel_active(&nv_io.lease,r->id))stop("VM lost active read");
    if(desk.menu!=r->menu){
        if(!tick_before(e->now,r->until))stop("VM desktop stalled behind IO");
        engine_due(e,r->until);
        return IO_PENDING;
    }
    if(!pending_io||!panel_valid||desk.dirty||desk.borrowed||desk.errors)
        stop("VM desktop failed to present during IO");
    return nv_step(&r->id,e);
}
// Gate retirement on real isochronous completions. The third preview
// must keep filling its DMA ring on the service stack before hot removal.
typedef struct { UsbPcm *pcm; UINT32 id; UINT64 until; } VmAudioRead;
static int vm_audio_read(void *ctx,Engine *e){
    VmAudioRead *r=ctx;
    UsbPcm *a=r->pcm;
    if(!channel_active(&nv_io.lease,r->id)||!a->active||a->error||a->finished)
        stop("VM lost stream during read");
    if(a->packets<64){
        if(!tick_before(e->now,r->until))stop("VM ISO stalled during IO");
        engine_due(e,r->until);
        return IO_PENDING;
    }
    if(!pending_io)stop("VM missing ISO suspension");
    return nv_step(&r->id,e);
}
static int vm_captured(void *ctx){
    (void)ctx;
    return hd.captures?IO_DONE:IO_PENDING;
}
// The slow caller may resume only after the fast control task has run to
// completion and a real read has retired on another queue. No wall-clock
// performance assumption is needed for this ordering check.
static IoTask vm_slow,vm_fast;
static IoWork vm_disk;
static unsigned vm_stage;
static int vm_fast_done(void *unused){
    (void)unused;
    return vm_stage==2&&vm_disk.result==IO_DONE;
}
static void vm_slow_run(void){
    volatile UINT64 cookie=0x681d3abae89f1a07ULL;
    if(io_probe(vm_fast_done,NULL,&vm_slow,ticks()+hz,ticks_ms(5))!=IO_DONE||
       cookie!=0x681d3abae89f1a07ULL||vm_fast.run||!pending_io)
        stop("VM work ordering");
    vm_stage=3;
}
static void vm_fast_run(void){
    if(!vm_slow.wait||!pending_io||vm_stage++)stop("VM missing suspended task");
    io_turn(&vm_fast);
    if(!vm_slow.wait||vm_stage!=1)stop("VM control reentry");
    io_delay(ticks_ms(1));
    vm_stage=2;
}
static int vm_joined(void *unused){
    (void)unused;
    return vm_stage==3;
}
static int vm_wake_step(void *ctx,Engine *e){
    (void)ctx;
    if(!timer_at_ticks(e->now,&command_wake))stop("VM nested wake queue");
    timer_dispatch(ticks());
    return IO_DONE;
}
static IoMutex vm_mutex;
static void vm_follower(void){
    io_lock(&vm_mutex);
    if(vm_stage++!=5)stop("VM premature lock handoff");
    io_unlock(&vm_mutex);
}
static void vm_leader(void){
    io_lock(&vm_mutex);io_lock(&vm_mutex);
    if(vm_stage++!=3||!task_start(&vm_fast,&vm_fast,vm_follower))
        stop("VM nested submission");
    task_yield(NULL);
    if(!vm_fast.wait||!vm_mutex.head||vm_stage++!=4)stop("VM lost child");
    io_unlock(&vm_mutex);
    if(!io_locked(&vm_mutex))stop("VM early release");
    io_unlock(&vm_mutex);
}
static void vm_parallel(void){
    UINT32 id=nv_begin(READ_SECTOR,nv.vol.disk.first,1,NULL);
    if(!id||!io_submit(&vm_disk,nv_step,&id,&nv)||
       !task_start(&vm_fast,&vm_fast,vm_fast_run)||
       !task_start(&vm_slow,&vm_slow,vm_slow_run))stop("VM submit tasks");
    if(io_probe(vm_joined,NULL,&desk,ticks()+2*hz,ticks_ms(5))!=IO_DONE||
       io_live()||executing||pending_io||channel_busy(&nv_io.lease)||
       u16le(nv.dma->data+510)!=0xaa55||vm_fast.work.result!=IO_DONE||
       vm_slow.work.result!=IO_DONE)stop("VM independent completions");
    if(!task_start(&vm_slow,&vm_slow,vm_leader))stop("VM lock owner");
    for(unsigned n=0;io_live()&&n<4;n++){
        Engine turn={ticks(),hz};io_advance(&turn);
        if(io_live()&&turn.delay)stop("VM missed lock wake");
    }
    if(io_live()||vm_stage!=6||io_locked(&vm_mutex)||vm_mutex.head||vm_mutex.tail)
        stop("VM lock drain");
    pages_put((UINTN)vm_fast.base);
    pages_put((UINTN)vm_slow.base);
    // A nested checkpoint can consume command_wake. Hand control back
    // before the pending telemetry refresh or frame can run.
    refresh_status=1;
    timers.woke=0;
    if(!io_submit(&vm_disk,vm_wake_step,NULL,&nv)||!engine_dispatch()||
       !timers.woke||!refresh_status||io_live()||timer_cancel(&command_wake))
        stop("VM nested wake deferred behind refresh");
    timers.woke=0;
}
// The real verifier must yield through C on the control stack and
// reject this synthetic image before issuing any hardware command.
static UINT8 *radio_image;
static void vm_verify_image(void){
    wifi_install(radio_image,WIFI_SCAN);
    pages_put((UINTN)radio_image);
    radio_image=NULL;
}
static void vm_radio_check(void){
    UINT64 before=available;
    radio_image=(void *)(UINTN)pages_get(IWL_FW_PAGES,0);
    if(!radio_image)stop("VM radio fixture");
    zero(radio_image,IWL_SIZE);
    if(!task_start(&radio_task,&wifi,vm_verify_image))stop("VM radio submit");
    unsigned turns=0;
    while(radio_task.run&&turns++<IWL_SIZE/256+2){
        Engine e={ticks(),hz};
        io_advance(&e);
        timer_dispatch(e.now);
        if(radio_task.run&&(e.delay||!io_busy(&wifi)))stop("VM lost radio task");
    }
    if(turns!=(IWL_SIZE+255)/256||io_live()||radio_image||wifi.verified||wifi.dma||
       wifi.owned||available+IO_STACK_PAGES!=before)stop("VM invalid radio image");
    pages_put((UINTN)radio_task.base);
    radio_task=(IoTask){0};
}
static void vm_remote_pair(void *buffer){
    if(lab_board(52,buffer,1023))stop("VM remote storage pair");
}
// Cancel the client after submission. Its stack buffer must stay live
// until the real write and close finish, then be safe to reuse immediately.
static void vm_remote_write(void *data){
    extern int ws_remote_open(const char *,unsigned,unsigned *);
    extern int ws_remote_io(unsigned,int,uint64_t,uint8_t *,unsigned,unsigned *);
    extern int ws_remote_close(unsigned);
    unsigned h,n;
    if(ws_remote_open("/efi/EFI/NVTest.txt",26,&h))stop("VM remote open");
    task_yield(NULL);
    if(ws_remote_io(h,1,0,data,7,&n)||n!=7||ws_remote_close(h))
        stop("VM remote write");
}
// Query each new snapshot. The active mode can move within the list.
static unsigned vm_mode_index(unsigned id,unsigned w,unsigned h,UiMode *target){
    UiMode modes[UI_MODE_MAX];
    unsigned current=UI_MODE_MAX,n=ui_modes(id,modes,&current);
    if(n<2||n>UI_MODE_MAX||current>=n||modes[current].width!=screen.width||
       modes[current].height!=screen.height||modes[current].millihz)
        stop("VM GPU mode inventory");
    unsigned pick=UI_MODE_MAX;
    for(unsigned i=0;i<n;i++){
        UiMode m=modes[i];
        if(m.millihz)stop("VM DISPI invented refresh");
        int smaller=m.width<=screen.width&&m.height<=screen.height&&
                    (m.width<screen.width||m.height<screen.height);
        if(w?(m.width==w&&m.height==h):smaller)pick=i;
    }
    if(pick==UI_MODE_MAX||pick==current)stop("VM GPU missing mode");
    if(target)*target=modes[pick];
    return pick;
}
static void vm_mode_geometry(unsigned w,unsigned h,int redraw){
    if(!bochs_y||!surface->scratch||gpu.failures||screen.width!=w||screen.height!=h||
       outputs.count!=1||outputs.heads[0].fb.width!=w||outputs.heads[0].fb.height!=h)
        stop("VM GPU desktop geometry");
    volatile uint16_t *d=bochs_y-BGA_Y;
    if(d[BGA_WIDTH]!=w||d[BGA_HEIGHT]!=h||d[BGA_PITCH]!=screen.pitch||d[BGA_BPP]!=32||
       d[BGA_ROWS]<2*h||d[BGA_X]||d[BGA_Y]!=gpu.front*h||(d[BGA_ENABLE]&0x43)!=0x41)
        stop("VM GPU live DISPI mode");
    if(!redraw)return;
    unsigned page=gpu.front,before=gpu.retired;
    desktop_draw();
    if(!panel_valid||desk.frame||gpu.retired!=before+1||gpu.front==page||d[BGA_Y]!=gpu.front*h)
        stop("VM GPU resized desktop pan");
}
// Remount to discard the filesystem cache. Restore through the same
// inventory and first desktop paint used at startup, with no open trial.
static void vm_reload_settings(unsigned w,unsigned h,int clock_off,uint64_t sequence){
    if(!ws_all_idle()||!nv_queue_idle()||!ws_mount())stop("VM workspace remount");
    settings_load();
    if(settings_warning||settings_sequence!=sequence)stop("VM settings generation");
    if(desk.clock_off!=clock_off)stop("VM saved clock");
    desktop_draw();
    if(gpu.restore||ui_mode_trial()||!panel_valid)stop("VM saved mode confirmation");
    if(pending_settings.dirty||pending_settings.due)stop("VM restore queued new save");
    vm_mode_geometry(w,h,0);
}
static void vm_modes(void){
    if(!clock_ready||ui_mode_trial()||shown(APP_SETTINGS))stop("VM GPU trial setup");
    if(!lab_enabled||!file_devices[0].rw)stop("VM writable workspace");
    Display boot=screen;
    int clock_off=desk.clock_off;
    unsigned id=connected.monitors[0].id,rev=ui_display_revision();
    UiMode target;
    unsigned small=vm_mode_index(id,0,0,&target);
    if(ui_try_mode(id,small,rev+1)||ui_mode_trial()||ui_display_revision()!=rev)
        stop("VM GPU accepted stale revision");
    vm_mode_geometry(boot.width,boot.height,0);
    if(!ui_try_mode(id,small,rev)||!ui_mode_trial()||ui_display_revision()==rev)
        stop("VM GPU start trial");
    unsigned w=target.width,h=target.height;
    vm_mode_geometry(w,h,1);
    if(!ui_confirm_mode(1)||ui_mode_trial())stop("VM GPU keep");
    vm_mode_geometry(w,h,0);

    settings_action(TOGGLE_CLOCK);
    settings_flush();
    // Simulate a restart at firmware geometry. Discard the unflushed
    // changes so neither value can come from the current desktop.
    unsigned reset=vm_mode_index(id,boot.width,boot.height,NULL);
    if(!ui_try_mode(id,reset,ui_display_revision())||!ui_confirm_mode(1))
        stop("VM reset to boot mode");
    settings_action(TOGGLE_CLOCK);
    vm_mode_geometry(boot.width,boot.height,0);
    vm_reload_settings(w,h,!clock_off,1);

    // Explicit revert and deadline expiry must both restore the *kept*
    // smaller mode. The timeout belongs to the driver, outside Settings.
    for(unsigned pass=0;pass<3;pass++){
        unsigned original=vm_mode_index(id,boot.width,boot.height,NULL);
        if(!ui_try_mode(id,original,ui_display_revision())||!ui_mode_trial())
            stop("VM GPU retry boot mode");
        vm_mode_geometry(boot.width,boot.height,0);
        if(pass==1){
            if(shown(APP_SETTINGS)||!timer_cancel(&trial.timer))stop("VM GPU trial timer");
            trial.deadline=ticks();trial.due=1;gpu_service();
        }else if(!ui_confirm_mode(pass==2))stop("VM GPU confirm");
        if(ui_mode_trial()||timer_cancel(&trial.timer))stop("VM GPU stuck trial");
        if(pass<2)vm_mode_geometry(w,h,0);
    }
    // Save the original settings in the other slot and check that the
    // newer record wins. Keep subsequent input and storage tests isolated.
    settings_action(TOGGLE_CLOCK);
    settings_flush();
    vm_reload_settings(boot.width,boot.height,clock_off,2);
    refresh_desktop();
    vm_mode_geometry(boot.width,boot.height,1);
    if(screen.pitch!=boot.pitch||screen.red_first!=boot.red_first)
        stop("VM GPU boot pitch or format");
    // A full TCG redraw can cross a telemetry deadline. Retire due
    // callbacks before the following interrupt delivery test.
    timer_dispatch(ticks());
}
static void vm_saver(void){
    // Advance only the idle sample. Keep USB, NVMe and the GPU on real time.
    desk.blank_minutes=1;
    for(unsigned key=0;key<2;key++){
        uint64_t end=ticks()+ticks_seconds(3);
        while(saver_busy()){
            vm_usb_service();desktop_tick();
            if(tick_before(end,ticks()))stop("VM held input before blanking");
            engine_idle(ticks(),hz/100,0);
        }
        saver_sample(ticks());
        saver_sample(saver.deadline-1);
        if(saver.blank)stop("VM early blank");
        saver_sample(saver.deadline);
        desktop_draw();
        if(!saver.blank||!saver.drawn||!panel_valid||desk.frame)stop("VM missing black frame");
        for(unsigned y=0;y<screen.height;y+=17)for(unsigned x=0;x<screen.width;x+=17)
            if(screen.pixels[y*screen.pitch+x])stop("VM visible desktop during blank");
        unsigned before=gpu.retired;
        int events=desk.events;
        desktop_draw();
        if(gpu.retired!=before)stop("VM blank redraw");
        __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)(key?',':'/')));
        end=ticks()+ticks_seconds(3);
        do{
            vm_usb_service();
            if(tick_before(end,ticks()))stop("VM missing wake");
            if(saver.blank||saver_busy())engine_idle(ticks(),hz/100,0);
        }while(saver.blank||saver_busy());
        if(!desk.dirty||desk.events!=events||desk.head!=desk.tail)stop("VM wake input leaked");
        desktop_draw();
        if(saver.drawn||!panel_valid||gpu.retired!=before+1||canvas_visible()->used<2)
            stop("VM missing wake frame");
    }
    desk.blank_minutes=0;
    saver_sample(ticks());
}
#ifdef NATIVE_VM_RESTART
// Two independent VM processes share only the emulated persistent media.
static void vm_cold_settings(void){
    if(!lab_enabled||!file_devices[0].rw||!clock_ready||settings_warning)stop("VM cold setup");
    unsigned id=connected.monitors[0].id;
    unsigned w=bochs_boot.width==800&&bochs_boot.height==600?640:800,h=w==640?480:600;
    if(!settings_sequence){
        unsigned pick=vm_mode_index(id,w,h,NULL);
        if(!ui_try_mode(id,pick,ui_display_revision())||!ui_confirm_mode(1))stop("VM cold mode");
        settings_action(TOGGLE_CLOCK);
        settings_action(SCREEN_SAVER);
        pointer_step(2);
        // Exercise the fast shutdown path without resetting the host test harness.
        power_pending=1;
        int submitted=settings_dispatch();
        power_pending=0;
        if(!submitted||!desktop_job.run)stop("VM cold submission");
        uint64_t end=ticks()+ticks_ms(5000);
        while((pending_settings.dirty||desktop_job.run)&&tick_before(ticks(),end)){
            engine_dispatch();
            if(pending_settings.dirty||desktop_job.run)engine_wait(end,0);
        }
        if(settings_sequence!=1||settings_warning||!ws_all_idle()||pending_settings.dirty||
           desktop_job.run)stop("VM cold write");
        stop("STORED");
    }
    if(settings_sequence!=1||gpu.restore||ui_mode_trial()||!desk.clock_off||desk.blank_minutes!=1||panel.pointer_step!=2||
       pending_settings.dirty)
        stop("VM cold restore");
    vm_mode_geometry(w,h,0);
    stop("RESTORED");
}
#endif
static void vm_elapsed_pump(void){
    UINT64 end=ticks()+4*hz;
    while(desk.head!=desk.tail||app_ready()||desktop_job.run||desk.frame){
        if(!tick_before(ticks(),end))stop("VM app turn stalled");
        engine_dispatch();
        if(desk.head!=desk.tail||app_ready()||desktop_job.run||desk.frame)engine_wait(end,0);
    }
}
static void vm_elapsed_start(int target){
    desktop_key(HID_LEFT_GUI,0);
    for(unsigned i=0;i<LAUNCHERS;i++){
        if(launchers[i].row.command==target){
            desktop_key(HID_ENTER,0);
            vm_elapsed_pump();
            return;
        }
        desktop_key(HID_DOWN,0);
    }
    stop("VM missing launcher");
}
static void vm_elapsed_install(void){
    vm_elapsed_start(GO_ELAPSED);
    if(foreground()!=APP_ELAPSED||elapsed.live!=1||elapsed.alarms!=1||
       elapsed.slot[0].version||elapsed.slot[0].step!=native_app_step)stop("VM built-in timer");
    desktop_key(HID_F9,0);vm_elapsed_pump();
    if(shown(APP_ELAPSED)||elapsed.alarms!=1)stop("VM timer minimize");
    vm_elapsed_start(APP_STORE);
    if(foreground()!=APP_STORE||store_available(0)!=2)stop("VM offline catalogue");
    desktop_key(HID_I,0);vm_elapsed_pump();
    if(store_installed(0)!=2)stop(store_status);
    // A clean reload must recover the installed file from the workspace.
    store_init();
    if(store_installed(0)!=2)stop("VM installed timer recovery");
    desktop_key(HID_ENTER,0);
}
static void vm_app_command(const char *command){
    nav_open(APP_CONSOLE);
    copy_text(term.input,sizeof term.input,command);
    desktop_key(HID_ENTER,0);vm_elapsed_pump();
}
// Exercise the public local Console path against a disposable workspace
// file. No untrusted native code or raw object enters the app interpreter.
static void vm_sandbox_check(void){
    static const char first[]="NAPP 1\ntitle Test\nline 1 {0}\non open\nset r0 4\nafter 60\n"
                              "on timer\nadd r0 1\non up\nadd r0 2\n";
    const char *path="/workspace/vm.napp",*run="app run /workspace/vm.napp";
    NativeInstance other=elapsed.slot[0].id;
    if(!store_write(path,first,sizeof first-1,0))stop("VM local app write");
    vm_app_command(run);
    if(foreground()!=APP_SANDBOX||!sandbox.active)stop("VM local app load");
    UINT64 end=ticks()+2*hz;
    while(sandbox.state.r[0]!=5){
        if(!tick_before(ticks(),end))stop("VM local app timer");
        engine_dispatch();
        if(sandbox.state.r[0]!=5)engine_wait(end,0);
    }
    desktop_key(HID_UP,0);vm_elapsed_pump();
    if(sandbox.state.r[0]!=7||sandbox.armed)stop("VM local app key");
    if(!store_write(path,"invalid",7,1))stop("VM invalid app write");
    vm_app_command(run);
    if(!sandbox.active||sandbox.state.r[0]!=7||foreground()!=APP_CONSOLE)stop("VM invalid app accepted");
    if(!store_write(path,sandbox_example,sizeof sandbox_example-1,1))stop("VM local app replace");
    vm_app_command(run);
    if(foreground()!=APP_SANDBOX||!sandbox.armed||!same_text(sandbox.program.title,"Break timer"))
        stop("VM local app replacement");
    vm_app_command("app stop");
    if(sandbox.active||sandbox_ready()||timer_cancel(&sandbox.alarm)||elapsed.slot[0].id!=other||
       ws_change(13,path,NULL)||!ws_idle())stop("VM local app cleanup");
    desktop_key(HID_W,MOD_CTRL);vm_elapsed_pump();
}
static void vm_elapsed_remove(void){
    vm_elapsed_pump();
    if(foreground()!=APP_ELAPSED2||elapsed.live!=2||elapsed.alarms!=2||
       elapsed.slot[1].step==native_app_step||elapsed_memory()!=APP_PAGE||
       elapsed.slot[1].version!=2)stop("VM loaded timer");
    NativeInstance first=elapsed.slot[0].id,second=elapsed.slot[1].id;
    vm_elapsed_start(APP_STORE);
    desktop_key(HID_DELETE,0);vm_elapsed_pump();
    if(store_installed(0)||elapsed.live!=2)stop("VM running uninstall");
    UINT64 due=elapsed.slot[1].alarm.due,end=due+2*hz;
    while(elapsed.slot[1].alarm.due==due){
        if(!tick_before(ticks(),end))stop("VM timer delivery");
        engine_dispatch();
        if(elapsed.slot[1].alarm.due==due)engine_wait(end,0);
    }
    if(same_text(elapsed.label[1].text,"0 sec")||elapsed.slot[1].id!=second||
       !elapsed.worst_step||elapsed.live!=2)stop("VM installed callback");
    desktop_key(HID_W,MOD_CTRL);vm_elapsed_pump();
    // Retire the installed instance between two rows of the same frame.
    Bounds b=desk.windows[APP_ELAPSED2].b;
    elapsed_snapshot();begin_frame();body_row=0;live_frames=1;
    frame_work.cursor.wake=DISPLAY_WAKE()-1;
    if(apps[APP_ELAPSED2].body(b)||body_row!=1)stop("VM paint pause");
    win_action(APP_ELAPSED2,WIN_CLOSE);elapsed_dispatch();
    live_frames=0;
    if(!apps[APP_ELAPSED2].body(b)||recording->failed)stop("VM paint resume");
    body_row=0;vm_elapsed_pump();
    if(elapsed.live!=1||elapsed.alarms!=1||elapsed.slot[1].id||elapsed_memory())stop("VM timer close");
    nav_open(APP_ELAPSED);
    if(elapsed.slot[0].id!=first||!shown(APP_ELAPSED))stop("VM timer restore");
    desktop_key(HID_W,MOD_CTRL);vm_elapsed_pump();
    if(elapsed.live||elapsed.alarms||elapsed.ready||timer_cancel(&elapsed.slot[0].alarm)||
       timer_cancel(&elapsed.slot[1].alarm))stop("VM timer retirement");
    vm_elapsed_start(GO_ELAPSED);
    if(!elapsed.slot[0].id||elapsed.slot[0].id==first||elapsed.slot[0].version||
       elapsed.slot[0].step!=native_app_step)stop("VM timer reopen");
    vm_sandbox_check();
    desktop_key(HID_W,MOD_CTRL);vm_elapsed_pump();
    if(elapsed.live||elapsed.ready||elapsed.alarms||desk.errors||desk.drops)
        stop("VM app teardown");
}
#include "nx64.h"
#include "nxcompile.h"
#include "modules.h"
#include "owner.h"
// Observe startup when the engine actually submits the host tasks.
static void vm_usb_start(void){
    UINT8 us[1024]={0};
    unsigned expected=10;
#ifdef VM_IOMMU
    expected++;
#endif
    if(xhost_count!=expected||usb_starting!=expected||usb_disk[0]||usb_disk[1])stop("VM USB startup blocked");
    UINT64 root_end=ticks()+3*hz;
    unsigned passes=0;
    for(;;){
        engine_dispatch();passes++;
        if(usb_starting){
            if(ticks()>=root_end)stop("VM controller startup deadline");
            engine_wait(root_end,0);
            continue;
        }
        unsigned pending=0;
        for(unsigned h=0;h<xhost_count;h++){
            XHost *c=xhosts+h;
#ifdef VM_IOMMU
            if(c->dev->key==0x8000a000){
                if(c->state!=X_NO_IRQ||c->mode||c->events||c->dcbaa)stop("VM IRQ isolation");
                continue;
            }
#endif
            if(c->state!=X_RUNNING)stop("VM controller start");
            for(unsigned j=1;j<=c->ports;j++)pending+=c->root[j].due!=0;
            for(unsigned j=0;j<c->used;j++){
                XSlot *s=c->slots_used[j];
                if(s&&!s->route&&s->probe_due)pending++;
            }
        }
        if(!pending&&usb_idle()&&usb_disk[0]&&usb_disk[1])break;
        if(ticks()>=root_end){zero(us,sizeof us);lab_board(10,us,1023);stop((const char*)us);}
        engine_wait(root_end,0);
    }
    if(passes<3)stop("VM USB missed deadlines");
}
static void vm_check(void){
#ifdef VM_IOMMU
    if(!boot_iommu||!eq(boot_iommu,(const UINT8 *)VM_IOMMU,4)||
       dma_guard.allows!=domain_admit||dma_guard.failed||dma_guard.denied)stop("VM IOMMU handoff");
    if(domains->amd?!(remap.reg[3]&1):!(remap.reg[3]>>63))stop("VM translation inactive");
#endif
    if(gpu.kind!=GPU_BOCHS||!bochs_y||!surface->scratch||gpu.retired<2||
       gpu.failures||outputs.count!=1||connected.count!=1||*bochs_y!=gpu.front*screen.height)
        stop("VM GPU scanout");
#ifdef NATIVE_VM_RESTART
    vm_cold_settings();
#endif
    unsigned before=gpu.retired,page=gpu.front;
    desktop_draw();
    if(gpu.retired!=before+1||gpu.front==page||*bochs_y!=gpu.front*screen.height)
        stop("VM GPU page switch");
    vm_modes();
    vm_nx64();
    vm_irq_check();
    vm_timer_check();
    vm_suspend_check();
    vm_parallel();
    vm_radio_check();
    unsigned features=SIMD_SSE2;
    if(cpu_leaf(1,0).c&(1u<<28)){
        features|=SIMD_AVX;
        if(cpu_leaf(7,0).b&32)features|=SIMD_AVX2;
        if((cpu_leaf(7,0).b&(1u<<16))&&(cpu_leaf(13,0).a&0xe0)==0xe0)features|=SIMD_AVX512;
        if(cpu_leaf(1,0).c&4096)features|=SIMD_FMA;
    }
    if(cpu_topology.cores!=VM_CORES||cpu_topology.packages!=1)stop("VM topology mismatch");
    if(cpu_topology.count!=VM_CPUS||speed_confirmed(31)!=VM_CPUS)stop("VM AP startup");
    for(unsigned k=0;k<VM_CPUS;k++){
        const Simd *s=k?(const Simd *)((const UINT8 *)speed_pages[k-1]+JOB_SIMD):&boot_simd;
        if(s->bits!=64||s->enabled!=features||s->verified!=features||
           s->selected>=FIR_PATHS||!s->cycles[s->selected])stop("VM SIMD dispatch");
    }
    if(!policy.root)stop("VM missing cache features");
    if(frame_type!=MT_WC)stop("VM framebuffer policy");
    if(!managed||!cache_dma(nv.dma,sizeof(*nv.dma),0))stop("VM RAM policy");
    vm_async_read();
    vm_owner_check();
    if(!cache_mmio(nv.mmio,8192))stop("VM NVMe policy");
    if(!hd.dev)stop("VM HDA missing");
    pci_write16(hd.dev->key,4,pci_read(hd.dev->key,4)&~2u);
    if(mapped(hd.dev,0,4096)||pci_read(hd.dev->key,4)&2)stop("VM passive PCI mapping");
    if(!ha_init())stop(sound.status);
    // USB may already be present. Explicitly exercise HDA first.
    for(unsigned in=0;in<2;in++){
        SoundChannel *c=sound.channels+in;
        unsigned j=0;
        while(j<c->count&&c->ports[j].usb)j++;
        if(j==c->count)stop("VM analog routes missing");
        c->selected=j;
    }
    if(!sound.channels[1].muted||sound.listening)stop("VM mic default");
    vm_elapsed_install();vm_elapsed_pump();
    unsigned app_bytes=elapsed_memory();
    sound_action(SOUND_PREVIEW,0,0);
    if(!sound.playing)stop("VM sound start");
    UINT8 latency_text[2048];
    // Exercise a real timer and workspace read during playback. QEMU
    // has no NIC here, so feed one ARP request directly to the wire handler.
    UINT64 due_mix=ticks()+ticks_us(100),audio_end=ticks()+hz;
    ElapsedSlot *app=elapsed.slot+1;
    if(!app->armed||!timer_at_ticks(due_mix,&app->alarm))stop("VM mixed alarm");
    for(unsigned i=0;i<16;i++)desktop_key(HID_LEFT,0);
    UINT8 arp[42]={[6]=2,[12]=8,6,0,1,8,0,6,4,0,1,2},local[6]={4};
    put32(arp+38,0xc0000201);
    if(lease_respond(arp,sizeof arp,local,0xc0000201)!=42||be16(arp+20)!=2||
       store_read("/workspace/native.cat",latency_text,sizeof latency_text)<=0)
        stop("VM mixed network or disk");
    UINT64 worst_turn=0;
    do{
        if(!sound.playing||!tick_before(ticks(),audio_end))stop("VM mixed delivery");
        UINT64 start=ordered_time();
        engine_dispatch();
        UINT64 turn=ordered_time()-start;
        if(turn>worst_turn)worst_turn=turn;
        if(app->alarm.due==due_mix)engine_wait(audio_end,0);
    }while(app->alarm.due==due_mix||desk.head!=desk.tail);
    if(!app->armed||!sound.playing||!ws_all_idle())stop("VM mixed overlap");
    while((sound.playing||audio_busy())&&ticks()<audio_end){engine_dispatch();engine_wait(audio_end,0);}
    if(!hd.complete||sound.playing)stop("VM sound DMA");
    if(!hd.irq||!audio_irqs)stop("VM audio interrupt");
    vm_elapsed_remove();
    if(elapsed_memory()||!ws_all_idle())stop("VM app leak");
    vm_nxcompile();
    vm_modules();
    sound_action(SOUND_MUTE,0,0);sound_action(SOUND_PREVIEW,0,0);
    if(sound.playing)stop("VM output mute");
    sound_action(SOUND_MUTE,1,0);
    if(!sound.listening)stop("VM input DMA start");
    // A parked block client must not starve the independent HDA ring.
    if(io_probe(vm_captured,NULL,&nv,ticks()+hz,hz)!=IO_DONE)
        stop("VM input DMA during IO");
    sound_action(SOUND_CLOSE,1,0);
    if(sound.listening||!sound.channels[1].muted)stop("VM mic mute");
    if(lab_board(38,latency_text,sizeof(latency_text))<160)stop("VM SIMD report");
    if(lab_board(36,latency_text,sizeof(latency_text))<500)stop("VM memory latency");
    bench_turn=vm_copy_yield;
    int copied=lab_board(37,latency_text,sizeof(latency_text)-1);
    bench_turn=benchmark_turn;
    if(copied<0){
        latency_text[-copied]=0;
        stop((char *)latency_text);
    }
    if(copied<100||!vm_other_page||!pages_put(vm_other_page))stop("VM memory copy");
    extern int ws_open(const char*,unsigned,unsigned*);
    extern int ws_close(unsigned);
    extern int ws_io(unsigned,int,uint64_t,uint8_t*,unsigned,unsigned*);
    if(!panel_valid||panel.phase!=NET_START||panel.ip||panel.ssh)stop("Initial desktop");
    ui_network(NET_LINK,0);
    unsigned points=panel.points;
    // A controller without MSI uses a bounded timer when the ring is
    // empty. A completed RX descriptor must bypass the wait.
    if(msi_live||!clock_ready)stop("VM unexpected IRQ mode");
    UINT64 initial_waits=idle_waits;
    ring->r[rd].flags=OWN;
    engine_dispatch();
    for(unsigned attempt=0;attempt<8&&idle_waits==initial_waits;attempt++)engine_wait(ticks()+hz,1);
    if(idle_waits!=initial_waits+1)stop("VM timer-only RX wait");
    ring->r[rd].flags=0;
    engine_wait(ticks()+hz,1);
    if(idle_waits!=initial_waits+1)stop("VM pending RX waited");
    // The deadline expired between the last poll and the queued redraw.
    // A fresh wake gets first turn, then the redraw must make progress.
    paint_charts=1;
    if(!timer_at_ticks(ordered_time(),&command_wake))stop("VM wake queue");
    if(lab_service(0)||!paint_charts||!timers.woke||engine_delay(ticks(),0,0)||timers.woke)
        stop("VM redraw before continuation");
    if(!timer_at_ticks(ordered_time(),&command_wake)||!lab_service(1)||timers.woke||!paint_charts)
        stop("VM immediate continuation");
    engine_dispatch();
    if(paint_charts)stop("VM deferred redraw lost");
    // Stretch the admission budget for TCG. An early device wake must
    // preserve the timer, and a later replacement cannot slide the guard.
    // A settings save or display timer from the preceding desktop test
    // can precede both synthetic deadlines. Deliver that work normally
    // before testing the order of TCP against the command timer alone.
    UINT64 setup_limit=ticks()+hz;
    while(timers.head&&tick_before(timers.head->due,ticks()+ticks_ms(6))){
        if(!tick_before(ticks(),setup_limit))stop("VM guard setup busy");
        UINT64 next=timers.head->due;
        if(tick_before(ticks(),next))engine_wait(next,0);
        engine_dispatch();
    }
    UINT64 budget=turn_budget;
    turn_budget=ticks_ms(10);
    UINT64 deadline=ticks()+ticks_ms(4);
    if(!timer_at_ticks(deadline,&command_wake)||timers.head!=&command_wake)stop("VM guard setup");
    tcp_due=deadline-ticks_ms(1);
    if(defer_turn(ticks()))stop("VM guard over TCP");
    // An expired callback hides the imminent wake at turn entry. Even
    // when TCP prevents waiting, neither refresh nor frame may start.
    NativeTimer earlier={.fire=vm_timeout};
    refresh_status=1;
    if(!timer_at_ticks(ordered_time(),&earlier)||lab_service(1)||!refresh_status||
       timers.head!=&command_wake)stop("VM refresh crossed wake");
    refresh_status=0;
    desk.dirty=1;
    tcp_due=deadline-ticks_ms(1);
    if(!timer_at_ticks(ordered_time(),&earlier)||lab_service(1)||!desk.dirty||
       timers.head!=&command_wake)stop("VM frame crossed wake");
    refresh_status=1;
    tcp_due=0;
    device_pending=1;
    if(!defer_turn(ticks())||device_pending||timers.head!=&command_wake||
       command_wake.due!=deadline||deferred_until!=deadline)stop("VM guard early IRQ");
    if(!timer_at_ticks(deadline+ticks_ms(1),&command_wake)||defer_turn(ticks())||
       !timer_cancel(&command_wake))stop("VM guard extension");
    deferred_until=0;
    turn_budget=budget;
    engine_dispatch();
    if(refresh_status)stop("VM deferred refresh lost");
    uint64_t sample[17]={0};
    uint8_t model[48]={0};
    if(!lab_telemetry(0,sample,model)||!sample[6]||
       lab_telemetry(1,sample,model)||lab_sample(2,sample,1)!=-1)
        stop("VM telemetry failed");
    unsigned yields=0;
    while(lab_sample(2,sample,0)<0){
        yields++;engine_dispatch();engine_wait(0,0);
    }
    if(!yields||!sample[2]||sample[5]<sample[3]||sample[2]+sample[11]!=1000||timer_cancel(&command_wake))
        stop("VM live timer sampling");
    if(lab_sample(4,sample,1)!=-1||irq_wait_mode!=IRQ_MEASURE)stop("VM trace arm");
    lab_sample_cancel();
    if(irq_wait_mode!=IRQ_IDLE||timer_cancel(&command_wake))stop("VM trace cancel");
    if(lab_sample(4,sample,1)!=-1)stop("VM trace restart");
    while(lab_sample(4,sample,0)<0){
        engine_dispatch();engine_wait(0,0);
    }
    if(!sample[2]||sample[2]>GAP_SAMPLES||!sample[3]||sample[3]>sample[4]||
       sample[4]>sample[5]||sample[5]>sample[1]||irq_scope.wait||irq_wait_mode!=IRQ_IDLE)
        stop("VM timer wake timing");
    if(lab_sample(8,sample,1)!=-1||!irq_scope.callback)stop("VM callback arm");
    while(lab_sample(8,sample,0)<0){
        engine_dispatch();engine_wait(0,0);
    }
    if(!sample[1]||sample[1]+sample[11]!=GAP_SAMPLES||
       sample[2]+sample[6]+sample[7]+sample[8]!=sample[1]||
       sample[13]!=sample[1]||sample[14]>sample[15]||sample[15]>sample[16]||
       command_wake.fire||command_wake.queue||irq_scope.callback||irq_wait_mode!=IRQ_IDLE)
        stop("VM callback accounting");
    if(lab_sample(10,sample,1)!=-1)stop("VM direct IRQ arm");
    while(lab_sample(10,sample,0)<0){
        engine_dispatch();engine_wait(0,0);
    }
    if(!sample[2]||sample[2]+sample[6]!=sample[1]||sample[1]+sample[11]!=GAP_SAMPLES||
       sample[13]!=sample[1]||command_wake.mode||command_wake.queue||irq_scope.callback)
        stop("VM direct IRQ accounting");
    if(lab_sample(10,sample,1)!=-1)stop("VM direct IRQ restart");
    lab_sample_cancel();
    if(command_wake.mode||command_wake.queue||command_wake.fire)stop("VM direct cancel");
    // A cold TCG translation can outlast a 100 us measurement period. Give
    // this independent delivery probe 5 ms and never dispatch or enter idle.
    NativeTimer probe_irq={.mode=TIMER_DIRECT,.fire=direct_callback};
    irq_scope.callback=1;
    uint64_t armed=clock_irqs,limit=ticks()+hz/10;
    if(!timer_after_ms(5,&probe_irq))stop("VM probe arm");
    while(!probe_irq.delivered&&tick_before(ticks(),limit))__asm__ volatile("pause");
    if(!probe_irq.delivered||tick_before(timed_sample.entered,probe_irq.due)||
       clock_irqs==armed||irq_sequence!=clock_irqs||irq_scope.wait)
        stop("VM foreground direct IRQ stamp");
    timer_cancel(&probe_irq);
    irq_scope.callback=0;
    timers.woke=0;
    // Let ordinary timer IRQs run after both completion and cancellation.
    if(lab_sample(8,sample,1)!=-1)stop("VM callback restart");
    lab_sample_cancel();
    uint64_t last_stamp=irq_stamp,last_seq=irq_sequence;
    if(lab_sample(2,sample,1)!=-1)stop("VM ordinary timer");
    uint64_t before_trace_check=clock_irqs;
    while(lab_sample(2,sample,0)<0){
        engine_dispatch();engine_wait(0,0);
    }
    if(clock_irqs==before_trace_check||irq_scope.callback||
       irq_stamp!=last_stamp||irq_sequence!=last_seq)stop("VM trace still active");
    UINT64 offline_end=ticks()+hz/2;
    while(ticks()<offline_end){engine_dispatch();engine_wait(offline_end,0);}
    if(panel.points<points+2||panel.ip||panel.ssh||panel.phase!=NET_LINK)stop("Offline desktop");
    if(!pci_device(nv.pci)||nv.pci!=0x80003800)stop("PCI location");
    UINT8 us[1024]={0};
    lab_board(10,us,1023);
    XHost *primary=usb_disk[0]->host,*peer=xhost_for(pci_device(0x80008000));
    if(!peer||peer==primary||usb_disk[1]->host==primary||
       usb_disk[0]->port!=usb_disk[1]->port)stop("VM shared USB port IDs");
    for(unsigned h=0;h<xhost_count;h++){
        XHost *c=xhosts+h;
        if(c->state==X_NO_IRQ)continue;
        if(c->state!=X_RUNNING||!c->mode||!c->cap||!cache_mmio((UINTN)c->cap,4096))
            stop("VM xHCI policy");
        if(!c->used||!c->slots_used[0]||c->slots_used[0]->host!=c)stop("VM host binding");
        for(unsigned j=0;j<h;j++)
            if(c->events==xhosts[j].events||c->dcbaa==xhosts[j].dcbaa)stop("VM shared USB rings");
    }
    unsigned keyboard=0;
    for(unsigned i=0;i<primary->used;i++){
        XSlot *u=primary->slots_used[i];
        if(!u)continue;
        if(u->ready&&u->cls==3&&u->protocol==1)keyboard++;
    }
    if(!keyboard||!usb_disk[1]->ready||usb_disk[1]->capacity!=32*1024*1024)stop((const char*)us);
    if(!primary->mode)stop("No USB vector");
    UINT64 hub_end=ticks()+3*hz;
    for(;;){
        vm_usb_service();
        unsigned mouse=0;
        for(unsigned j=0;j<primary->used;j++){
            XSlot *u=primary->slots_used[j];
            if(!u)continue;
            if(u->route==0x15432&&u->ready&&u->cls==3&&u->protocol==2)mouse++;
        }
        if(mouse)break;
        UINT64 t=ticks();
        if(t>=hub_end){zero(us,sizeof us);lab_board(10,us,1023);stop((const char*)us);}
        UINT64 wait=vm_usb_delay(t,hub_end-t);
        if(wait)engine_idle(ticks(),wait,0);
    }
    // A separate USB sink captures only USB samples, never HDA.
    SoundChannel *out=sound.channels;
    for(unsigned k=0;k<out->count&&!sound_usb(0);k++)sound_action(SOUND_SELECT,0,0);
    XSlot *headset=sound_usb(0);
    if(!headset||!headset->audio||!out->muted)stop("VM USB audio discovery");
    sound_action(SOUND_PREVIEW,0,0);
    if(sound.playing)stop("VM USB mute");
    sound_action(SOUND_MUTE,0,0);
    UsbPcm *pcm=headset->audio->stream;
    for(int pass=0;pass<2;pass++){
        sound_action(SOUND_PREVIEW,0,0);
        if(!sound.playing)stop("VM ISO start");
        audio_end=ticks()+2*hz;
        while((sound.playing||audio_busy())&&ticks()<audio_end){
            engine_dispatch();engine_wait(audio_end,0);
        }
        if(sound.playing||pcm->packets!=171||pcm->error||pcm->pipe.fault||pcm->pipe.configured)
        {
            char reason[192],*r=number(append_text(reason,"VM ISO pass "),pass);
            r=number(append_text(r," packets "),pcm->packets);
            r=number(append_text(r," error "),pcm->error);
            r=number(append_text(r," pipe "),pcm->pipe.fault);
            r=number(append_text(r," code "),headset->host->code);
            append_text(append_text(r," "),sound.status);
            stop(reason);
        }
    }
    sound_action(SOUND_PREVIEW,0,0);
    if(!sound.playing)stop("VM ISO restart");
    VmAudioRead read={pcm,nv_begin(READ_SECTOR,nv.vol.disk.first,1,NULL),ticks()+hz};
    if(!read.id||io_await(vm_audio_read,&read,&nv)!=IO_DONE||
       u16le(nv.dma->data+510)!=0xaa55)stop("VM audio under storage load");
    unsigned ports=out->count;
    UINT64 audio_free=available;
    __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)'|'));
    audio_end=ticks()+3*hz;
    while((out->count==ports||!usb_idle()||audio_busy())&&ticks()<audio_end){
        engine_dispatch();engine_wait(audio_end,0);
    }
    if(sound_usb(0)||sound.playing||out->count+1!=ports||available!=audio_free+6)
        stop("VM USB audio detach");
    nav_open(GO_SETTINGS+SEC_DEVICES);
    desktop_tick();
    unsigned initial_devices=manager.usb;
    int children=0;
    for(int j=0;j<manager.tree.count;j++)if(manager.tree.nodes[j].depth==8)children++;
    if(initial_devices!=19||!children||desk.errors)stop("Device Manager USB hierarchy");
    UINT64 free_usb=available;
    for(unsigned test=0;test<22;test++){
        unsigned op=(test==0||test==21)?0:(test&1)?1:2;
        UINT8 mark=op==0?'?':op==1?'@':'+';
        __asm__ volatile("outb %0,$0xe9"::"a"(mark));
        UINT64 until=ticks()+3*hz,before=usb_irqs;
        for(;;){
            vm_usb_service();
            int key=0,ready=0;
            for(unsigned i=0;i<primary->used;i++){
                XSlot *u=primary->slots_used[i];
                if(!u)continue;
                if(u->cls==3&&u->protocol==1&&u->ready){key+=u->keys;ready++;}
            }
            if(usb_idle()&&((!op&&key)||(op==1&&!ready)||(op==2&&ready)))break;
            UINT64 t=ticks();
            if(t>=until){
                zero(us,sizeof us);lab_board(10,us,1023);stop((const char*)us);
            }
            UINT64 wait=vm_usb_delay(t,until-t);
            if(wait)engine_idle(ticks(),wait,0);
        }
        if(usb_irqs==before)stop("No USB IRQ wake");
        desktop_tick();
        if(manager.usb!=initial_devices-(op==1)||desk.errors)stop("Device Manager USB hotplug");
        if(op==1&&available!=free_usb+5)stop("USB slot not released");
        if(op==2&&available!=free_usb)stop("USB DMA leak");
    }
    if(primary->removed!=10||primary->quarantined||primary->attached!=19)stop("Slot counts");
    win_action(APP_SETTINGS,WIN_CLOSE);select_section(SEC_SYSTEM);
    vm_saver();
    __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)'%'));
    UINT64 m_end=ticks()+3*hz;
    while(!panel.pointer||panel.mx==(int)screen.width/2){
        UINT64 t=ticks();
        if(t>=m_end)stop("Mouse motion failed");
        engine_idle(t,m_end-t,0);vm_usb_service();
    }
    desktop_tick();
    if(!panel.identify||desk.errors||desk.drops)stop("Desktop identification");
    panel.identify=0;
    for(unsigned phase=0;phase<9;phase++){
        UINT8 marker=(UINT8[]){'[',']',';','=',':','&','(','_',')'}[phase];
        __asm__ volatile("outb %0,$0xe9"::"a"(marker));
        UINT64 end=ticks()+6*hz;
        if(phase<2){
            VmDeskRead r={nv_begin(READ_SECTOR,nv.vol.disk.first,1,NULL),phase?MENU_NONE:MENU_START,end};
            UINT64 calls=suspended_io;
            if(!r.id||io_await(vm_desktop_read,&r,&nv)!=IO_DONE||
               calls+1!=suspended_io||u16le(nv.dma->data+510)!=0xaa55)
                stop("VM keyboard under storage load");
            continue;
        }
        for(;;){
            vm_usb_service();desktop_tick();
            if((phase==2&&foreground()==APP_SETTINGS&&!desk.section&&!desktop_charts())||
               (phase==3&&foreground()==-1&&!desk.menu)||
               (phase==4&&foreground()==APP_FILES&&browser.count&&!desk.menu)||
               (phase==5&&desk.menu&&desk.menu!=MENU_START)||
               (phase==6&&foreground()==APP_CONSOLE&&same_text(term.input,"A1"))||
               (phase==7&&same_text(term.input,"Ab1")&&desk.locks==3)||
               (phase==8&&desk.locks==1&&term.editor.pos==3))break;
            if(desk.errors)stop("Desktop frame overflow");
            if(ticks()>=end)stop(((const char*[]){"Left Windows key","Right Windows key",
                "No Settings key","Win+D failed","No Files key","No context menu",
                "Shift or numpad","Caps or Left arrow","End or Caps release"})[phase]);
            engine_idle(ticks(),hz/30,0);
        }
    }
    // Route a real emulated HID wheel report through xHCI to About.
    nav_open(GO_SETTINGS+SEC_ABOUT);
    win_action(APP_SETTINGS,WIN_MAXIMIZE);
    Scroll range=app_scroll(APP_SETTINGS);
    if(range.limit<2)stop("Short About page");
    int initial_row=range.limit/2;
    scroll_to(range,initial_row);
    desktop_draw();
    __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)'{'));
    UINT64 wheel_end=ticks()+3*hz;
    while(about.offset==initial_row){
        vm_usb_service();desktop_tick();
        if(ticks()>=wheel_end){
            zero(us,sizeof us);lab_board(10,us,1023);stop((const char*)us);
        }
        engine_idle(ticks(),hz/30,0);
    }
    if(desk.section!=SEC_ABOUT||desk.errors)stop("About scroll");
    win_action(APP_SETTINGS,WIN_CLOSE);
    desk.menu=0;file_go("/usb2");
    for(int j=0;j<browser.count;j++)
        if(same_text(browser.items[j].name,"second.txt")||same_text(browser.items[j].name,"SECOND.TXT"))browser.sel=j;
    file_open();
    if(browser.mode!=FILE_VIEW)stop(browser.status);
    if(!same_text(browser.preview[0],"SECOND!"))
        stop("Desktop file preview");
    conceal();desktop_draw();
    if(desk.errors||desk.drops||foreground()!=-1||!ws_idle())stop("Desktop cleanup");
    nav_open(APP_MONITOR);desktop_tick();
    unsigned draws=desk.presents;
    live_frames=1;
    zero(us,sizeof us);
    if(lab_board(52,us,1023))stop("VM storage sample");
    // Charge the retained console stack separately from USB DMA. Verify
    // the exact delta here so the detach checks still detect a single leak.
    if(remote_job.base||available!=free_usb)stop("VM pre-command page count");
    lab_async(vm_remote_pair,us);
    if(!remote_job.run||remote_job.pages!=32||available+32!=free_usb)
        stop("VM command stack charge");
    free_usb-=32;
    while(!lab_async_done()){
        engine_dispatch();
        engine_wait(0,0);
    }
    if(io_test.good!=1||!nv_queue_idle())stop("VM storage step");
    lab_board_cancel(52);
    if(irq_wait_mode!=IRQ_IDLE||io_test.alarm.fire||timer_cancel(&io_test.alarm))
        stop("VM storage cancel");
    int mixed;
    while(!(mixed=lab_board(52,us,1023))){
        if(channel_busy(&nv_io.lease))stop("VM outstanding ticket");
        engine_dispatch();
    }
    if(mixed<0||io_test.alarm.fire||irq_wait_mode!=IRQ_IDLE||
       desk.presents==draws||desk.errors||!ws_idle())stop("VM mixed storage load");
    // A slice can now defer before its first row if the clock expired.
    while(desk.frame){timer_dispatch(ticks());desktop_resume();}
    live_frames=0;
    conceal();desktop_draw();
    unsigned uf=0,ud=0;UINT8 ub[7]={0};
    cp(ub,(const UINT8*)"NVMEOK",7);
    if(!usb_disk[0]||usb_volume_type(0)!=4||ws_open("/usb/proof.txt",26,&uf)||
       ws_io(uf,1,0,ub,7,&ud)||ud!=7||ws_close(uf)||ws_open("/usb/proof.txt",1,&uf)||
       ws_io(uf,0,0,ub,7,&ud)||ud!=7||!eq(ub,(const UINT8*)"NVMEOK",7)||
       ws_close(uf)||ws_open("/usb/write.bin",26,&uf)||usb_eject(0)||
       ws_io(uf,1,0,ub,7,&ud)||ud!=7||ws_close(uf))stop("USB FAT write or protection");
    extern int ws_audit(unsigned,unsigned*);
    unsigned audit[8]={0};
    int checking=ws_audit(0,audit);
    if(checking||ws_all_idle()||usb_eject(0))stop("VM live exFAT audit");
    unsigned turns=0;
    do{
        engine_dispatch();
        checking=ws_audit(0,audit);
    }while(!checking&&++turns<512);
    if(checking!=1||audit[0]!=2||audit[2]||!ws_all_idle())stop("exFAT allocation check");
    unsigned other=0;
    if(!usb_disk[1]||ws_open("/usb2",64,&other)||!ws_open("/usb2/proof.txt",26,&uf))
        stop("USB second mount");
    if(ws_open("/usb/proof.txt",1,&uf))stop("USB initial open");
    unsigned hub_root=0;
    for(unsigned i=0;i<primary->used;i++)if(primary->slots_used[i]&&primary->slots_used[i]->route==0x15432)
        hub_root=primary->slots_used[i]->port;
    XSlot *sibling=xfind(primary,hub_root,1);
    if(!sibling||!sibling->ready)stop("USB sibling missing");
    // Removing the same port on another controller must leave this tree intact.
    if(!xfind(peer,hub_root,0))stop("Peer hub missing");
    for(unsigned step=0;step<2;step++){
        UINT64 end=ticks()+4*hz;
        __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)(step?'$':'#')));
        for(;;){
            vm_usb_service();
            XSlot *root=xfind(peer,hub_root,0);
            if(xfind(primary,hub_root,1)!=sibling||!sibling->ready)stop("Cross-controller removal");
            if(usb_idle()&&(step?(root&&root->ready):!root))break;
            UINT64 now=ticks();
            if(now>=end)stop("Peer USB hotplug");
            UINT64 wait=vm_usb_delay(now,end-now);
            if(wait)engine_idle(ticks(),wait,0);
        }
    }
    if(available!=free_usb||peer->removed!=1||peer->quarantined)stop("Peer DMA reuse");
    for(unsigned phase=0;phase<4;phase++){
        UINT8 mark=(const UINT8[]){'~','^','<','>'}[phase];
        __asm__ volatile("outb %0,$0xe9"::"a"(mark));
        UINT64 deadline=ticks()+4*hz;
        for(;;){
            vm_usb_service();
            int mouse=0;
            for(unsigned i=0;i<primary->used;i++){
                XSlot *u=primary->slots_used[i];
                if(!u)continue;
                if(u->route==0x15432&&u->ready&&u->cls==3&&u->protocol==2)mouse++;
            }
            if(xfind(primary,hub_root,1)!=sibling||!sibling->ready)stop("USB sibling detached");
            if(usb_idle()&&phase==0&&!mouse&&!panel.pointer&&!xfind(primary,hub_root,2)){
                if(available!=free_usb+25||primary->quarantined)stop("USB branch leak");
                break;
            }
            if(usb_idle()&&phase==1&&mouse){
                if(available!=free_usb)stop("USB branch reuse");
                break;
            }
            if(usb_idle()&&phase==2&&!usb_disk[0])break;
            if(usb_idle()&&phase==3&&usb_disk[0])break;
            UINT64 t=ticks();
            if(t>=deadline){
                zero(us,sizeof us);lab_board(10,us,1023);stop((const char*)us);
            }
            UINT64 delay=vm_usb_delay(t,deadline-t);
            if(delay)engine_idle(ticks(),delay,0);
        }
    }
    if(!ws_io(uf,0,0,ub,7,&ud)||!ws_close(uf))stop("Stale USB file handle");
    if(ws_open("/usb/proof.txt",1,&uf)||ws_io(uf,0,0,ub,7,&ud)||
       ud!=7||!eq(ub,(const UINT8*)"NVMEOK",7)||ws_close(uf)||
       primary->quarantined||usb_volume_type(0)!=5)stop("USB NTFS remount");
    if(ws_open("/usb/retained.bin",26,&uf)||ws_io(uf,1,0,ub,7,&ud)||ud!=7||
       ws_close(uf))stop("USB NTFS write");
    extern int ws_next(unsigned,char*,unsigned*);
    char uname[256];unsigned attrs[3];
    if(ws_next(other,uname,attrs)||ws_close(other)||ws_open("/usb2/second.txt",1,&uf)||
       ws_io(uf,0,0,ub,7,&ud)||ud!=7||!eq(ub,(const UINT8*)"SECOND!",7)||ws_close(uf))
        stop("Other USB mount changed");
    if(!usb_eject(0)||available!=free_usb||!ws_open("/usb/proof.txt",1,&uf))stop("Eject");
    if(!memory_check())stop("Memory test failed");
    if(!nv_irq_mode)stop("Missing vector");
    unsigned h=0,done=0;
    UINT8 payload[7]={'N','V','M','E','O','K',0},readback[7]={0};
    lab_async(vm_remote_write,payload);
    Engine turn={ticks(),hz};
    io_advance(&turn);
    if(!remote_job.run||lab_async_done())stop("VM remote submission");
    lab_async_drain();
    if(remote_job.run||remote_call.arg||remote_call.ready||!ws_all_idle()||
       !nv_queue_idle())stop("VM disconnected write drain");
    vm_client_check();
    if(ws_open("/efi/EFI/NVTest.txt",1,&h) ||
       ws_io(h,0,0,readback,7,&done) || done!=7 ||
       ws_close(h) || !eq(payload,readback,7))stop("NVMe write test failed");
    if(!nv_irqs)stop(nv_waits?"No NVMe interrupts":"No NVMe waits");
    if(!nv_irq_mode)stop("NVMe IRQ timeout");
    if(speed_confirmed(31)!=VM_CPUS || !vm_ratio(12)||speed_confirmed(12)!=VM_CPUS||
       !vm_ratio(31)||speed_confirmed(31)!=VM_CPUS){
        __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)('A'+!!workers_online+2*!!speed_pages[2]+4*speed_confirmed(31))));
        stop("CPU shared request failed");
    }
    if(!identity_root||identity_active()!=identity_root)stop("VM boot page root");
    for(unsigned i=0;i<worker_count;i++)
        if(*(volatile UINT64 *)(speed_pages[i]+AP_ROOT/4)!=identity_root)stop("VM worker page root");
    uint64_t result[9]={0};
    #define CHECKJOB(cond) do{if(!(cond)){ \
        const char *hx="0123456789abcdef"; \
        UINT32 values[12]={__LINE__,result[1],result[2],result[4],result[5],(UINT32)hz, \
          speed_pages[0][JOB_REQUEST/4],speed_pages[0][JOB_ACK/4],speed_pages[1][JOB_REQUEST/4],speed_pages[1][JOB_ACK/4],speed_pages[2][JOB_REQUEST/4],speed_pages[2][JOB_ACK/4]}; \
        for(unsigned u=0;u<12;u++){for(int j=7;j>=0;j--)__asm__ volatile("outb %0,$0xe9"::"a"(hx[(values[u]>>(j*4))&15])); \
        __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)' '));} \
        __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)'!'));stop("Job test failed");}}while(0)
    CHECKJOB(clock_ready&&clock_irqs&&worker_irqs);
    vm_inference();
    UINT64 replies=worker_irqs;
    for(unsigned j=0;j<worker_count;j++)CHECKJOB(speed_pages[j][AP_TIMER_COUNT/4]>0);
    CHECKJOB(interrupts_enabled()&&ether_irqs>0);
    CHECKJOB(!vm_core(0,1,result)&&!vm_core(VM_CPUS,0,result));
    for(unsigned k=4;k<VM_CPUS;k++){
        CHECKJOB(vm_core(k,1,result)==1&&result[2]==1&&result[4]>0);
        CHECKJOB(result[1]==cpu_topology.location[k].hardware_id);
        CHECKJOB(vm_core(k,4,result)==1&&!result[2]);
    }
    for(unsigned k=1;k<=3;k++)
        CHECKJOB(vm_core(k,k,result)==1&&result[2]==k&&result[4]>0);
    CHECKJOB(worker_irqs>replies);
    CHECKJOB(vm_core(1,2,result)==-1);
    CHECKJOB(vm_ratio(15));
    io_delay(ticks_ms(30));
    for(unsigned k=1;k<=2;k++){
        CHECKJOB(vm_core(k,0,result)==1&&result[4]>1024);
        CHECKJOB(vm_core(k,4,result)==1&&result[2]==0);
    }
    io_delay(ticks_ms(1100));
    CHECKJOB(vm_core(3,0,result)==1&&!result[2]&&result[5]>=hz);
    CHECKJOB(speed_pages[2][AP_TIMER_COUNT/4]>=2);
    if(turbo_state!=TURBO_SKIPPED)stop("Unexpected VM Turbo change");
    const char *ht="0123456789abcdef";
    // The VM trace is a fixed fixture format, independent of the SSH text report.
    const BootDisk *disk=&nv.vol.disk;
    const UINT32 info[]={nv.stage,nv.err,nv.id,nv.ns,disk->bytes,(UINT32)disk->blocks,
        disk->blocks>>32,nv.read_count,disk->part,(UINT32)disk->count,nv.vol.spc,
        nv.vol.bytes[0],nv.vol.bytes[1],nv.vol.native_crc,nv.pci,
        elapsed.worst_late*1000000000/hz,elapsed.worst_step*1000000000/hz,
        elapsed.skipped,app_bytes,sizeof elapsed,worst_turn*1000000000/hz};
    // Refuse a live file without ejecting media, then close the remaining
    // USB disk and the real emulated NVMe controller on the desktop task.
    if(ws_open("/efi/EFI/NVTest.txt",1,&h)||!power_request(2)||power_request(1))
        stop("VM power request");
    power_service();
    if(power_pending||power_active||usb_closing||!power_dialog.error||
       !desk.showing||!usb_disk[1]||ws_close(h))stop("VM power cancellation");
    power_prompt(POWER_NONE);
    UINT64 power_end=ticks()+10*hz,parked=suspended_io;
    lab_poweroff();
    power_service();
    if(!power_active||desktop_job.run!=power_action||vm_handoffs)
        stop("VM synchronous shutdown");
    while(!vm_handoffs&&tick_before(ticks(),power_end)){
        if(lab_service(0)!=2)stop("VM power admission");
        if(!vm_handoffs)engine_wait(power_end,0);
    }
    if(vm_handoffs!=1||power_active!=POWER_WAITING||desktop_job.run||desktop_job.wait||
       executing||io_granted||pending_io||io_busy(&desktop_job))stop("VM power handoff ownership");
    if(desk.showing||lab_enabled||esp_enabled||usb_disk[1])stop("VM power device drain");
    if((reg_get(0x1c)&14)!=8)stop("VM power NVMe acknowledgement");
    if(nv_irq_mode||nv_prepared||!device_irq_available(pci_device(nv.pci),NULL))
        stop("VM storage IRQ still enabled");
    for(unsigned i=0;i<xhost_count;i++)if(xhosts[i].mode)
        stop("VM USB IRQ still enabled");
    // A separate deadline must run while the detached reset timer is live.
    // Neither another engine turn nor a duplicate command may post it again.
    UINT64 response=power_response.due;
    NativeTimer progress={.fire=vm_timeout};
    unsigned prior_fired=vm_fired;
    if(power_request(2)||!timer_at_ticks(response-ticks_ms(250),&progress))
        stop("VM reset timer setup");
    while(power_active==POWER_WAITING&&tick_before(ticks(),power_end)){
        if(lab_service(0)!=2||desktop_job.run||desktop_job.wait||vm_handoffs!=1||
           power_response.due!=response)stop("VM repeated power handoff");
        if(power_active==POWER_WAITING)engine_wait(power_end,0);
    }
    if(power_active!=POWER_FAILED||tick_before(ticks(),response)||vm_fired!=prior_fired+1||
       timer_cancel(&progress)||timer_cancel(&power_response))stop("VM reset timer progress");
    if(lab_service(0)!=2||vm_handoffs!=1||!power_pending||power_request(2)||
       desktop_job.run||parked!=suspended_io)stop("VM power terminal state");
    for(unsigned i=0;i<xhost_count;i++)
        if(xhosts[i].state==X_RUNNING||xhosts[i].state==X_HALTING||
           xhosts[i].state==X_HALT_FAILED)stop("VM USB shutdown");
    for(unsigned j=0;j<sizeof info/sizeof *info;j++){
        for(int i=7;i>=0;i--)__asm__ volatile("outb %0,$0xe9"::"a"(ht[(info[j]>>(i*4))&15]));
        __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)' '));
    }
    __asm__ volatile("outb %0,$0xe9"::"a"((UINT8)'!'));
}
