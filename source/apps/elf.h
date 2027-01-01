// Trusted local applications only. Accept exactly the two independently
// compiled Elapsed objects. No general linking, imports or relocations.
#ifndef NATIVE_ELAPSED_ELF_H
#define NATIVE_ELAPSED_ELF_H
#include "../sdk/native.h"
enum { APP_PAGE=4096, APP_STATE=16 };
typedef struct {
    _Alignas(16) NativeAppInfo info;
    unsigned text,length;
} AppImage;
static int app_compatible(const NativeAppInfo *m){
    return m->bytes==sizeof *m&&m->major==N_APP_MAJOR&&m->min_minor<=N_APP_MINOR&&
        !(m->required&~(uint64_t)(N_TEXT|N_ALARM))&&!m->reserved&&m->state_bytes<=APP_STATE;
}
// Parse each immutable object on the build host. The startup image needs
// only the verified descriptor and an exact match against the complete pin.
#if defined(APP_PIN_BUILD)||defined(APP_PIN_TEST)
#include <elf.h>
_Static_assert(sizeof(Elf64_Ehdr)==64&&sizeof(Elf64_Shdr)==64&&sizeof(Elf64_Sym)==24,"ELF64");
static int app_string(const uint8_t *bytes,const Elf64_Shdr *strings,unsigned at,const char *s){
    while(at<strings->sh_size){
        if(bytes[strings->sh_offset+at++]!=(uint8_t)*s)return 0;
        if(!*s++)return 1;
    }
    return 0;
}
// The GCC fixture is deliberately narrow. Reject extra sections, including
// unwinding, executable stack requests and even unused relocation tables.
static int app_parse(const uint8_t *bytes,unsigned length,AppImage *out){
    static const uint8_t ident[16]={0x7f,'E','L','F',2,1,1};
    static const struct {const char *name;unsigned type,flags;} profile[]={
        {"",SHT_NULL,0},{".text",SHT_PROGBITS,SHF_ALLOC|SHF_EXECINSTR},
        {".data",SHT_PROGBITS,SHF_ALLOC|SHF_WRITE},{".bss",SHT_NOBITS,SHF_ALLOC|SHF_WRITE},
        {".rodata",SHT_PROGBITS,SHF_ALLOC},
        {".note.GNU-stack",SHT_PROGBITS,0},{".symtab",SHT_SYMTAB,0},
        {".strtab",SHT_STRTAB,0},{".shstrtab",SHT_STRTAB,0}
    };
    Elf64_Ehdr h;Elf64_Shdr s[sizeof profile/sizeof profile[0]];
    if(!bytes||length<sizeof h+sizeof s||length>APP_PAGE)return 0;
    __builtin_memcpy(&h,bytes,sizeof h);
    for(unsigned i=0;i<sizeof ident;i++)if(h.e_ident[i]!=ident[i])return 0;
    if(h.e_type!=ET_REL||h.e_machine!=EM_X86_64||h.e_version!=EV_CURRENT||
       h.e_entry||h.e_phoff||h.e_flags||
       h.e_ehsize!=sizeof h||h.e_phentsize||h.e_phnum||h.e_shentsize!=sizeof *s||
       h.e_shnum!=sizeof s/sizeof *s||h.e_shstrndx!=8||h.e_shoff!=length-sizeof s||
       (h.e_shoff&7))return 0;
    __builtin_memcpy(s,bytes+h.e_shoff,sizeof s);
    uint64_t end=sizeof h;
    for(unsigned i=0;i<h.e_shnum;i++){
        if(s[i].sh_type!=profile[i].type||s[i].sh_flags!=profile[i].flags||s[i].sh_addr)return 0;
        if(i!=6&&(s[i].sh_link||s[i].sh_info||s[i].sh_entsize))return 0;
        if(!i){
            if(s[i].sh_name||s[i].sh_addralign||s[i].sh_size||s[i].sh_offset)return 0;
            continue;
        }
        uint64_t a=s[i].sh_addralign;
        // sh_addralign constrains the loaded address. GNU as may pack a
        // 16-byte-aligned record on an 8-byte boundary in the file.
        uint64_t file_align=a>8?8:a;
        if(!a||a>APP_PAGE||(a&(a-1))||(s[i].sh_offset&(file_align-1))||s[i].sh_offset<end||
           s[i].sh_offset>h.e_shoff||s[i].sh_size>h.e_shoff-s[i].sh_offset)return 0;
        end=s[i].sh_offset+s[i].sh_size;
    }
    for(unsigned i=0;i<h.e_shnum;i++)if(!app_string(bytes,s+8,s[i].sh_name,profile[i].name))return 0;
    Elf64_Sym sym[4];
    if(!s[1].sh_size||s[2].sh_size||s[3].sh_size||s[4].sh_size!=sizeof(NativeAppInfo)||
       s[4].sh_addralign>_Alignof(AppImage)||s[5].sh_size||
       s[6].sh_size!=sizeof sym||s[6].sh_link!=7||s[6].sh_info!=2||s[6].sh_entsize!=sizeof *sym)return 0;
    __builtin_memcpy(sym,bytes+s[6].sh_offset,sizeof sym);
    // Null, local absolute FILE, global FUNC and global OBJECT, in that order.
    static const unsigned types[]={0,4,0x12,0x11},sections[]={0,0xfff1,1,4};
    static const char *const names[]={"","elapsed.c","native_app_step","native_app_info"};
    for(unsigned i=0;i<4;i++){
        if(sym[i].st_info!=types[i]||sym[i].st_other||sym[i].st_shndx!=sections[i]||sym[i].st_value||
           sym[i].st_size!=(i<2?0:s[sections[i]].sh_size)||
           !app_string(bytes,s+7,sym[i].st_name,names[i]))return 0;
    }
    _Alignas(16) NativeAppInfo info;
    __builtin_memcpy(&info,bytes+s[4].sh_offset,sizeof info);
    if(!app_compatible(&info))return 0;
    *out=(AppImage){info,(unsigned)s[1].sh_offset,(unsigned)s[1].sh_size};
    return 1;
}
#endif
#ifndef APP_PIN_BUILD
#include "pins.h"
// Copy only after the complete, host-owned file matches a pinned version.
// No storage address or mutable package record survives this operation.
static int app_load(const uint8_t *bytes,unsigned n,unsigned version,uint8_t *page,AppImage *image){
    if(n>APP_PAGE||!page||((uintptr_t)page&(APP_PAGE-1)))return 0;
    const uint8_t *pin=elapsed_pin(version,bytes,n);
    if(!pin)return 0;
    *image=pin==elapsed_v1?(AppImage)ELAPSED_ONE:
           pin==elapsed_v2?(AppImage)ELAPSED_TWO:(AppImage)ELAPSED_RELEASE;
    if(!app_compatible(&image->info)||!image->length||image->text>=n||image->length>n-image->text)return 0;
    __builtin_memcpy(page,pin+image->text,image->length);
    // Serialise instruction fetch when reusing a previously executed slot.
    unsigned leaf=0;
    __asm__ volatile("cpuid":"+a"(leaf)::"rbx","rcx","rdx","memory");
    return 1;
}
#endif
#endif
