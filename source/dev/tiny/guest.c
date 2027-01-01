#include "runtime.h"
#include "tcc.h"
#undef CONFIG_TCC_SEMLOCK
#include "libtcc.c"
#ifdef TCC_TARGET_X86_64
#include "nxlink.h"
#endif
int guest(const char *source){
    TCCState *s=tcc_new();
    tcc_set_error_func(s,NULL,error);
    s->nostdlib=s->nostdinc=1;
    tcc_set_output_type(s,TCC_OUTPUT_MEMORY);
    tcc_add_include_path(s,".");
#ifdef TCC_TARGET_X86_64
    if(tcc_compile_string(s,source))abort();
    return nx_link(s);
#else
    tcc_add_symbol(s,"puts",print_line);
    if(tcc_compile_string(s,source)||tcc_relocate(s,TCC_RELOCATE_AUTO))abort();
    int (*entry)(void)=tcc_get_symbol(s,"main");
    if(!entry)error(NULL,"Missing main");
    message(2,NULL);
    return entry();
#endif
}
