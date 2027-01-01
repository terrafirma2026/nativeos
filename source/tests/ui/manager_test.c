#include "desktop_fixture.h"

static void memory_cases(void){
    uint8_t r[34]={17};
    assert(!memory_record(r,13)&&!memory_record(r,34));
    r[13]=32;r[32]=0x55;r[33]=8;
    MemoryModule *m=memory_record(r,34);
    assert(m&&m->bytes==(8ULL<<30)&&m->speed==2133);
    r[13]=0x80;r[12]=8;
    assert(memory_record(r,14)->bytes==8192);
    r[13]=0x7f;r[12]=0xff;r[30]=1;
    assert(memory_record(r,32)->bytes==(64ULL<<30));
    assert(!memory_record(r,31)->bytes&&hardware.incomplete);
    r[13]=0xff;assert(!memory_record(r,34)->bytes);
    for(int i=0;i<32;i++)memory_record(r,34);
    assert(hardware.count==MODULE_LIMIT);
    memset(&hardware,0,sizeof hardware);
    puts("PASS firmware memory records, missing, short, KB, MB, extended and unknown sizes");
}
static void click_on(Bounds b){
    mouse_event((UiInput){.x=b.x+b.w/2,.y=b.y+b.h/2,.buttons=1});
    mouse_event((UiInput){.x=b.x+b.w/2,.y=b.y+b.h/2});
}
static void menu_power(int off){
    key_event(HID_LEFT_GUI,0);assert(desk.menu==MENU_START);
    key_event(HID_END,0);if(!off)key_event(HID_UP,0);
    key_event(HID_ENTER,0);
    assert(power_dialog.request==(off?POWER_OFF:POWER_RESTART)&&!power_dialog.apply&&!desk.menu);
}
static void power_cases(void){
    menu_power(0);key_event(HID_ENTER,0);assert(!power_calls&&!power_dialog.request);
    menu_power(1);key_event(HID_TAB,0);key_event(HID_ENTER,KEY_REPEAT);assert(!power_calls);
    key_event(HID_ESC,0);assert(!power_dialog.request);
    menu_power(0);key_event(HID_RIGHT,0);key_event(HID_ENTER,0);
    assert(power_calls==1&&!power_off&&!power_dialog.request);
    // Pointer launch and confirmation, with no real power calls linked.
    click_on((Bounds){8,task_y,80,26});assert(desk.menu==MENU_START);
    click_on((Bounds){desk.menu_x,desk.menu_y+6+35*(LAUNCHERS+1),212,35});
    assert(power_dialog.request==POWER_OFF);
    click_on(button_rect(power_bounds(),dialog_buttons[DIALOG_APPLY]));
    assert(power_calls==2&&power_off&&!power_dialog.request);
    menu_power(0);opened=1;key_event(HID_TAB,0);key_event(HID_ENTER,0);
    assert(power_dialog.error&&power_calls==2);opened=0;
    key_event(HID_ENTER,0);assert(!power_dialog.request);
    menu_power(1);remote_opened=1;key_event(HID_TAB,0);key_event(HID_ENTER,0);
    assert(ws_idle()&&power_dialog.error&&power_calls==2);remote_opened=0;
    key_event(HID_ENTER,0);assert(!power_dialog.request);
    pad.dirty=1;menu_power(1);key_event(HID_TAB,0);key_event(HID_SPACE,0);
    assert(power_calls==2&&pad.dirty&&foreground()==APP_NOTEPAD&&!power_dialog.request);
    pad.dirty=0;win_action(APP_NOTEPAD,WIN_CLOSE);
    puts("PASS Start menu Restart and Shut down, mouse, keyboard, cancellation, transfer and unsaved edits");
}
static uint64_t fixture_key(UsbInfo u){
    if(!u.controller)u.controller=2;
    return port_key(u);
}
static void manager_cases(void){
    fixture_machine();
    char text[96];processor_name(text);assert(same_text(text,"Intel Core i5-6500T"));
    nav_request(9);
    assert(foreground()==APP_SETTINGS&&desk.section==SEC_DEVICES);
    Bounds b=desk.windows[APP_SETTINGS].b,area=device_area(b);
    Tree *t=&manager.tree;
    assert(manager.usb==3&&t->count==34&&tree_value(t)==HW_ROOT);
    assert(pci_reads==mock_count&&usb_reads==mock_slots);
    select_section(SEC_SYSTEM);nav_request(9);device_sync();
    assert(pci_reads==mock_count&&usb_reads==mock_slots);
    assert(port_info(fixture_key(mock_usb[2])).port==17&&usb_reads==mock_slots+1);
    puts("PASS one PCI and USB inventory pass, no rebuild on restore, one selected USB slot read");
    key_event(HID_LEFT,0);assert(t->visible==1);
    key_event(HID_RIGHT,0);key_event(HID_RIGHT,0);assert(tree_value(t)==HW_CPU);
    key_event(HID_RIGHT,0);key_event(HID_RIGHT,0);assert(tree_value(t)==HW_CORE);
    key_event(HID_LEFT,0);assert(tree_value(t)==HW_CPU);
    key_event(HID_ENTER,0);assert(t->visible==13);
    int x=tree_indent(area,&t->nodes[t->rows[1]]);
    click_on((Bounds){x,area.y+TREE_PITCH,12,16});assert(t->visible==17);
    tree_index(t,HW_NET);key_event(HID_RIGHT,0);key_event(HID_RIGHT,0);
    assert(tree_value(t)==HW_PCI+5);
    key_event(HID_END,0);assert(tree_value(t)==HW_SYSTEM&&t->offset);
    key_event(HID_PAGE_UP,0);assert(t->selected==t->visible-1-device_scroll(b).rows);
    key_event(HID_HOME,0);assert(tree_value(t)==HW_ROOT&&!t->offset);
    app_wheel(APP_SETTINGS,-1,area.x+9);assert(t->offset==3);
    uint64_t target=fixture_key(mock_usb[2]);tree_index(t,target);
    mock_usb[3]=(UsbInfo){.port=4,.cls=9,.ready=1};
    mock_usb[4]=(UsbInfo){.port=4,.route=1,.cls=3,.protocol=2,.ready=1};
    media++;apps_media_changed();
    assert(manager.usb==5&&tree_value(t)==target);
    uint64_t child=fixture_key(mock_usb[4]);tree_index(t,child);
    assert(tree_value(t)==child&&t->nodes[t->rows[t->selected]].depth==4);
    key_event(HID_LEFT,0);assert(tree_value(t)==fixture_key(mock_usb[3]));
    key_event(HID_LEFT,0);assert(!t->nodes[t->rows[t->selected]].open);
    // A nested path cannot collide with its sibling or the same route on another root.
    mock_usb[5]=(UsbInfo){.port=4,.route=2,.cls=9,.ready=1};
    mock_usb[6]=(UsbInfo){.port=4,.route=0x12,.cls=3,.protocol=2,.ready=1};
    mock_usb[7]=(UsbInfo){.port=5,.cls=3,.protocol=2,.ready=1};
    uint64_t nested=fixture_key(mock_usb[6]);
    assert(nested!=child&&nested!=fixture_key(mock_usb[7]));
    media++;apps_media_changed();
    assert(tree_value(t)==fixture_key(mock_usb[3])&&!t->nodes[t->rows[t->selected]].open);
    // Swap a folded hub with a different hub and check that only the
    // original path stays closed. Neither slot carries its previous state.
    UsbInfo swap=mock_usb[3];mock_usb[3]=mock_usb[5];mock_usb[5]=swap;
    media++;apps_media_changed();
    assert(tree_value(t)==fixture_key(mock_usb[5])&&!t->nodes[t->rows[t->selected]].open);
    swap=mock_usb[3];mock_usb[3]=mock_usb[5];mock_usb[5]=swap;
    media++;apps_media_changed();
    key_event(HID_RIGHT,0);tree_index(t,nested);
    assert(tree_value(t)==nested&&t->nodes[t->rows[t->selected]].depth==5);
    device_port(text,mock_usb[6]);assert(same_text(text,"Port 4.2.1"));
    key_event(HID_LEFT,0);assert(tree_value(t)==fixture_key(mock_usb[5]));
    mock_usb[5]=mock_usb[6]=mock_usb[7]=(UsbInfo){0};
    media++;apps_media_changed();
    // Moving a device to a different internal slot preserves its USB port identity.
    tree_index(t,target);mock_usb[5]=mock_usb[2];mock_usb[2]=(UsbInfo){0};
    assert(!port_info(target).port);
    media++;apps_media_changed();assert(tree_value(t)==target&&manager.usb==5);
    mock_usb[5]=(UsbInfo){0};media++;apps_media_changed();
    assert(manager.usb==4&&tree_value(t)==HW_USB);
    key_event(HID_LEFT,MOD_ALT);assert(desk.section==SEC_SYSTEM);
    key_event(HID_RIGHT,MOD_ALT);assert(desk.section==SEC_DEVICES);
    for(unsigned i=0;i<HW_PCI_LIMIT;i++)mock_pci[i].address=i<<8;
    mock_count=HW_PCI_LIMIT;hardware.count=MODULE_LIMIT;
    media++;device_refresh();assert(t->count==HW_PCI_LIMIT+4+MODULE_LIMIT+4+HW_SYSTEM);
    hw_tree.valid=0; // Replace the simulated boot inventory.
    mock_pci[100]=(PciInfo){.cls=0x0c0330,.ports=4,.address=0x1a000};
    mock_usb[6]=(UsbInfo){.controller=100,.port=4,.cls=9,.ready=1};
    mock_usb[7]=(UsbInfo){.controller=100,.port=4,.route=1,.cls=3,.ready=1};
    media++;device_refresh();
    uint64_t other=fixture_key(mock_usb[7]);
    assert(manager.usb==6&&other!=child&&port_info(other).controller==100);
    tree_index(t,other);assert(tree_value(t)==other);
    key_event(HID_LEFT,0);assert(tree_value(t)==fixture_key(mock_usb[6]));
    key_event(HID_LEFT,0);assert(!t->nodes[t->rows[t->selected]].open);
    key_event(HID_LEFT,0);assert(tree_value(t)==HW_PCI+100);
    fixture_cpus.count=CPU_LIMIT;
    mock_slots=HW_USB_LIMIT;
    for(unsigned i=0;i<mock_slots;i++)mock_usb[i]=(UsbInfo){.port=i+1,.cls=3,.ready=1};
    media++;device_refresh();assert(manager.usb==mock_slots);
    assert(t->count==HW_PCI_LIMIT+mock_slots+MODULE_LIMIT+CPU_LIMIT+HW_SYSTEM);
    for(int i=0;i<t->count;i++){
        t->nodes[i].open=1;device_label(t->nodes[i].key,text,sizeof text);assert(*text);
    }
    tree_index(t,HW_ROOT);assert(t->visible==t->count);
    key_event(HID_S,0);assert(foreground()==APP_SETTINGS);
    mock_pci[7].store_row=STORE_FILTER+1;
    tree_index(t,HW_PCI+7);
    key_event(HID_S,0);assert(foreground()==APP_STORE&&store_selected==STORE_FILTER);
    key_event(HID_ESC,0);store_selected=0;
    click_on(device_package_button(b));assert(foreground()==APP_STORE&&store_selected==STORE_FILTER);
    key_event(HID_ESC,0);assert(foreground()==APP_SETTINGS);
    puts("PASS Device Manager opens the matching Store row from keyboard and pointer");
    tree_index(t,HW_ROOT);
    key_event(HID_END,0);assert(t->selected==t->count-1&&t->offset==device_scroll(b).limit);
    puts("PASS hardware tree, keyboard, pointer, scroll, hub children, hotplug, stable keys and capacity");
}
#include "drivers/pci/bridge.h"
static void connection_cases(void){
    uint8_t owner[256]={0};
    assert(pci_secondary(owner,0,0x020100,3)==1&&pci_upstream(owner,1<<16)==4);
    assert(pci_secondary(owner,1,0x020201,0)==2&&pci_upstream(owner,2<<16)==1);
    pci_secondary(owner,2,0x020102,2); // Back edge
    assert(pci_upstream(owner,1<<16)==4);
    pci_secondary(owner,0,0x020100,1);
    assert(!pci_upstream(owner,1<<16)); // Conflicting bridges
    mock_count=4;mock_slots=6;hw_tree.valid=0;
    mock_pci[0]=(PciInfo){.cls=0x060400,.parent=4};
    mock_pci[2].parent=1;mock_pci[2].dma_bits=64;
    mock_pci[3]=(PciInfo){.cls=0x060400};
    mock_usb[0]=(UsbInfo){.port=1,.route=0x32,.cls=3,.protocol=1,.ready=1};
    mock_usb[1]=(UsbInfo){.port=1,.route=2,.cls=9,.ready=1};
    mock_usb[2]=(UsbInfo){.port=1,.cls=9,.ready=1};
    mock_usb[3]=mock_usb[0]; // Slot handover
    mock_usb[4]=(UsbInfo){.port=1,.route=0x302,.cls=3};
    mock_usb[5]=(UsbInfo){.controller=4,.port=1};
    media++;device_refresh();
    assert(hw_tree.count==3&&manager.usb==3);
    assert(hw_tree.link[4].first==1&&hw_tree.link[1].first==3);
    assert(hw_tree.link[3].first==5&&hw_tree.link[5].first==6&&hw_tree.link[6].first==7);
    Tree *t=&manager.tree;
    for(int i=0;i<t->count;i++)t->nodes[i].open=1;
    tree_index(t,fixture_key(mock_usb[0]));
    assert(tree_value(t)==fixture_key(mock_usb[0])&&t->nodes[t->rows[t->selected]].depth==7);
    pci_reads=usb_reads=0;topology_sync();
    assert(!pci_reads&&!usb_reads);
    term.written=0;strcpy(term.input,"devices");terminal_run();
    assert(pci_reads==4&&usb_reads==3);
    assert(strstr(term.lines[8],"MSI / DMA64"));
    assert(strstr(term.lines[15],"#7 <- #6   Port 1.2.3"));
    assert(strstr(term.lines[16],"USB HID report / Ready / Host #3"));
    mock_usb[1]=(UsbInfo){0};media++;device_refresh();
    assert(manager.usb==1&&!port_info(fixture_key(mock_usb[0])).port);
    assert(tree_value(t)==HW_PCI+2);
    mock_usb[1]=(UsbInfo){.port=1,.route=2,.cls=3};
    media++;device_refresh();assert(manager.usb==2);
    puts("PASS bridge ownership, controller and hub ancestry, stale paths and console parity");
}
int main(void){
    memory_cases();
    desktop_width=2560;desktop_height=1440;task_y=desktop_height-BAR_H;
    for(int i=0;i<APPS;i++){desk.order[i]=i;desk.windows[i].b=apps[i].initial;}
    desk.last_section=desk.next_section=-1;
    power_cases();manager_cases();connection_cases();
}
