// Isolated controller records, never passed to a live driver.
static UiMonitor mock_outputs[DISPLAY_MAX];
static unsigned mock_heads,mock_revision,mock_detected,mock_applied,mock_refused;
static UiMode mock_modes[UI_MODE_MAX];
static unsigned mock_mode_head,mock_mode_count,mock_current,mock_before,mock_trial,mock_keep;
static unsigned ui_mode_trial(void){return mock_trial;}
static unsigned ui_modes(unsigned id,UiMode *out,unsigned *current){
    if(id!=mock_mode_head)return 0;
    memcpy(out,mock_modes,mock_mode_count*sizeof *out);
    *current=mock_current;
    return mock_mode_count;
}
static void mock_set_mode(unsigned choice){
    for(unsigned i=0;i<mock_heads;i++)if(mock_outputs[i].id==mock_mode_head){
        mock_outputs[i].width=mock_modes[choice].width;
        mock_outputs[i].height=mock_modes[choice].height;
    }
    mock_current=choice;mock_revision++;
}
static int ui_try_mode(unsigned id,unsigned choice,unsigned rev){
    assert(!desk.borrowed&&id==mock_mode_head&&choice<mock_mode_count&&rev==mock_revision);
    if(mock_trial||mock_refused)return 0;
    mock_before=mock_current;mock_trial=15;mock_set_mode(choice);
    return 1;
}
static int ui_confirm_mode(int keep){
    assert(!desk.borrowed&&mock_trial);
    if(mock_refused)return 0;
    if(keep)mock_keep++;else mock_set_mode(mock_before);
    mock_trial=0;return 1;
}
static unsigned ui_display_revision(void){return mock_revision;}
static unsigned ui_monitors(UiMonitor *out){
    memcpy(out,mock_outputs,mock_heads*sizeof *out);return mock_heads;
}
static int ui_arrange(const UiMonitor *out,unsigned count){
    assert(!desk.borrowed&&count==mock_heads);
    if(mock_refused)return 0;
    memcpy(mock_outputs,out,count*sizeof *out);
    mock_revision++;mock_applied++;return 1;
}
static void ui_detect(void){assert(!desk.borrowed);mock_detected++;}
static int ui_primary_rect(Damage *out){
    int x=0,y=0;
    const UiMonitor *primary=NULL;
    for(unsigned i=0;i<mock_heads;i++){
        const UiMonitor *m=mock_outputs+i;
        if(m->primary)primary=m;
        if(!display_independent(m))continue;
        if(m->x<x)x=m->x;
        if(m->y<y)y=m->y;
    }
    if(!primary)return 0;
    *out=(Damage){-x,-y,primary->width,primary->height};return 1;
}
static PciInfo mock_pci[HW_PCI_LIMIT]={
    {.id=0x191f8086,.cls=0x060000},
    {.id=0x19128086,.address=0x1000,.cls=0x030000},
    {.id=0xa2af8086,.address=0xa000,.cls=0x0c0330,.driver="Native xHCI",.ports=22,.irq=1,.status=DEVICE_RUNNING},
    {.id=0xa2828086,.address=0xb800,.cls=0x010601},
    {.id=0x503015b7,.address=0x10000,.cls=0x010802,.driver="Native NVMe",.status=DEVICE_READY,.irq=2},
    {.id=0x816810ec,.address=0x20000,.cls=0x020000,.revision=21,.driver="RTL8168H",.status=DEVICE_LINK,.irq=1},
    {.id=0x24fd8086,.address=0x30000,.cls=0x028000,.msi=1},
    {.id=0xa2f08086,.address=0xfb00,.cls=0x040300},
    {.id=0xa2eb8086,.address=0xd800,.cls=0x060400},
    {.id=0xa2a38086,.address=0xfc00,.cls=0x0c0500},
    {.id=0xa2b18086,.cls=0x118000},{.id=0xa2ba8086,.cls=0x078000},
    {.id=0xa2948086,.cls=0x060400},{.id=0xa2978086,.cls=0x060400},
    {.id=0xa2c88086,.cls=0x060100},{.id=0xa2a18086,.cls=0x058000}
};
static UsbInfo mock_usb[HW_USB_LIMIT]={
    {.port=2,.cls=3,.protocol=1,.ready=1,.vid=0x320f,.pid=0x5061,.speed=1},
    {.port=9,.vid=0x8087,.pid=0xa2b,.speed=1},
    {.port=17,.cls=8,.ready=1,.speed=4,.vid=0x058f,.pid=0x6387,.capacity=476500ULL<<20,
     .mount=1,.writable=1,.format="exFAT"}
};
static unsigned mock_count=16,pci_reads,usb_reads;
static unsigned hw_pci_count(void){return mock_count;}
static CpuTopology fixture_cpus={.count=4,.cores=4,.packages=1};
static const CpuTopology *hw_topology(void){return &fixture_cpus;}
static unsigned hw_load(unsigned i){return 7+i;}
static PciInfo hw_pci(unsigned i){assert(i<mock_count);pci_reads++;return mock_pci[i];}
static unsigned mock_slots=8;
static unsigned hw_usb_revision(void){return media;}
static void hw_usb_index(void){
    for(unsigned i=0;i<mock_slots;i++){
        UsbInfo u=hw_usb(i);
        port_add(i,u.controller,u.port,u.route,u.cls==9);
    }
}
static UsbInfo hw_usb(unsigned i){assert(i<HW_USB_LIMIT);usb_reads++;UsbInfo u=mock_usb[i];if(!u.controller)u.controller=2;return u;}
static void fixture_machine(void){
    strcpy(model_name,"OptiPlex 3050");strcpy(manufacturer,"Dell Inc.");
    strcpy(hardware.processor,"Intel(R) Core(TM) i5-6500T CPU @ 2.50GHz");
    hardware.modules[0]=(MemoryModule){"DIMM1",8ULL<<30,2133};
    hardware.modules[1]=(MemoryModule){"DIMM2",8ULL<<30,2133};
    hardware.count=2;hardware.installed=16ULL<<30;
}
