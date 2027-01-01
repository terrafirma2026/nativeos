// Desktop status goes directly to the same bounded writer as other reports.
// Requests are consumed on the next desktop tick.
static void desktop_report(Report *r,unsigned request){
    if(request)desktop_request(request);
    SAY("Desktop | ");
    int id=foreground();
    SAY(id<0?"Home":apps[id].name);
    if(id==APP_FILES&&computer())SAY(" / Computer");
    if(id==APP_NOTEPAD){
        if(pad.dirty)SAY(" / unsaved");
        if(pad.conflict)SAY(" / changed on disk");
    }
    if(id==APP_SETTINGS){SAY(" / ");SAY(sections[desk.section]);}
    if(id==APP_SETTINGS&&desk.section==SEC_DEVICES){
        SAY(" | PCI ");DEC(hw_pci_count());
        SAY(" | USB ");DEC(manager.usb);
        SAY(" | DIMMs ");DEC(hardware.count);
        SAY(" | nodes ");DEC(manager.tree.count);
    }
    if(power_dialog.request)SAY(" | power prompt");
    if(id==APP_SETTINGS&&desk.section==SEC_ABOUT){
        Scroll s=about_scroll(desk.windows[id].b);
        SAY(" | row ");DEC(s.top+1);
        SAY(" / ");DEC(about.count);
        if(about.next)SAY(" | auto-scroll");
    }
    if(desk.menu==MENU_START)SAY(" | Start open");
    SAY(desk.solid?" | Solid":" | Alpine");
    SAY(" | events ");DEC(desk.events);
    SAY(" | dropped ");DEC(desk.drops);
    SAY(" | render errors ");DEC(desk.errors);
    SAY(" | presents ");DEC(desk.presents);
    SAY(" | commands ");DEC(canvas_visible()->used);
    if(id==APP_FILES){SAY(" | entries ");DEC(browser.count);}
    SAY(" | desktop items ");DEC(folder.count);
    if(request)SAY(" | view queued");
    ENDL();
}
