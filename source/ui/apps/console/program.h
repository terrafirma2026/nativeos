#pragma once
// Load on the normal desktop file stack. Parse a private copy before
// replacing anything, and never hold a workspace handle across app events.
static unsigned program_read(const char *path,uint8_t *buffer,unsigned limit){
    unsigned a[3],h,n=0,rev=ws_revision(0);
    if(!ws_idle()||ws_open(path,1,&h))return 0;
    int ok=!ws_stat(NULL,h,a)&&!a[2]&&a[0]&&a[0]<=limit&&(a[1]&0170000)==0100000&&
           !ws_io(h,0,0,buffer,a[0],&n)&&n==a[0];
    if(ws_close(h)||!ok||rev!=ws_revision(0))return 0;
    return n;
}
#if defined(NATIVE_X64_HOST)||defined(NATIVE_USB_MODULES)
#include "drivers/modules/format.h"
// Apps and drivers use the same snapshot. Callers own the temporary pages
// after successful validation. No workspace handle survives this call.
static uint8_t *terminal_image(const char *path,unsigned *length,unsigned *entry){
    if(desk.borrowed)return NULL;
    const char *ext=path;
    for(const char *p=path;*p;p++)if(*p=='.')ext=p;
    if(!same_text(ext,DRIVER_EXT)||ext==path||ext[-1]=='/'||!note_home_path(path)){
        terminal_line("Choose a " DRIVER_EXT " file under Home.");return NULL;
    }
    uint64_t base=pages_get((NX64_CAP+4095)/4096,0);
    if(!base){terminal_line("Insufficient memory.");return NULL;}
    uint8_t *file=(void *)(uintptr_t)base;
    unsigned n=program_read(path,file,NX64_CAP);
    if(!driver_image(file,n,entry)){
        pages_put(base);
        terminal_line(n?"Wrong architecture or invalid image.":"Unreadable, changed or oversized file.");
        return NULL;
    }
    *length=n-NX64_HEADER;
    return file;
}
#endif
