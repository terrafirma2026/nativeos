// Only the local Console starts a driver. The runtime selects and owns
// the device. An ordinary app launch never delegates driver privileges.
#include "platform/inventory.h"
#include "program.h"
static const char *module_load(unsigned slot,const uint8_t *code,unsigned length,unsigned entry);
static const char *module_run(unsigned slot);
static const char *module_unload(unsigned slot);
static const char *driver_install(const uint8_t *,unsigned,unsigned);
static const char *driver_uninstall(unsigned);
static void driver_list(void);

static void terminal_driver_help(void){
    terminal_line("Drivers run with full hardware access. Use trusted files.");
#ifdef NATIVE_X64_HOST
    terminal_line("driver check    Exercise bundled read-only PCI drivers");
#endif
    terminal_line("driver list | run N | unload N    N is the slot shown by driver list");
    terminal_line("driver load /workspace/name" DRIVER_EXT "    This session");
    terminal_line("driver install /workspace/name" DRIVER_EXT "    Now and at boot");
    terminal_line("driver uninstall ID    Remove a saved installation");
#ifdef NATIVE_X64_HOST
    terminal_line("driver replace N /workspace/name" DRIVER_EXT "");
#endif
#ifdef NATIVE_TINYCC
    terminal_line("driver example pci | edu | pch | sata    Open C source in Notepad");
#endif
}
static void terminal_driver_image(unsigned slot,const char *path,int install){
    unsigned length,entry;
    uint8_t *file=terminal_image(path,&length,&entry);
    if(!file)return;
    const char *message=install?driver_install(file,length+NX64_HEADER,entry):module_load(slot,file+NX64_HEADER,length,entry);
    pages_put((uintptr_t)file);
    terminal_line(message);
}
static void terminal_driver(const char *cmd){
    if(desk.borrowed)return;
#ifdef NATIVE_X64_HOST
    if(same_text(cmd,"check")){terminal_report(68);return;}
#endif
    if(same_text(cmd,"list")){driver_list();return;}
    if(begins(cmd,"load ")){terminal_driver_image(0,cmd+5,0);return;}
    if(begins(cmd,"install ")){terminal_driver_image(0,cmd+8,1);return;}
#ifdef NATIVE_TINYCC
    if(begins(cmd,"example ")){
        const char *name=cmd+8;
        const char *source=same_text(name,"pci")?tiny_driver_pci:
                           same_text(name,"edu")?tiny_driver_edu:
                           same_text(name,"pch")?tiny_driver_pch:
                           same_text(name,"sata")?tiny_driver_sata:NULL;
        if(!source){terminal_line("Choose driver example pci, edu, pch or sata.");return;}
        terminal_example(source,1,"Run > Build .nx64...   /   Load in Console with driver load PATH");
        return;
    }
#endif
    int replace=begins(cmd,"replace "),run=begins(cmd,"run ");
    int remove=begins(cmd,"uninstall ");
    if(!remove&&!replace&&!run&&!begins(cmd,"unload ")){terminal_driver_help();return;}
    const char *s=cmd+(remove?10:replace?8:run?4:7);
    unsigned slot=0;
    // Reject zero, aliases with leading zeros and overflow before any I/O.
    if(*s!='0')while(*s>='0'&&*s<='9'&&slot<=HW_PCI_LIMIT)slot=slot*10+(*s++-'0');
    if(!slot||slot>HW_PCI_LIMIT||(replace?(*s!=' '||!s[1]):!!*s)){
        terminal_line("Use a slot number from driver list. Type driver for help.");
        return;
    }
    if(replace)terminal_driver_image(slot,s+1,0);
    else if(remove)terminal_line(driver_uninstall(slot));
    else terminal_line(run?module_run(slot):module_unload(slot));
}
