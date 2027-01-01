// LGPL-2.1-or-later. TinyCC cross-linker for Native's flat x86-64 ABI.
// Link relative to the image base. PC-relative references need no loader work.
enum { NX_TEXT=0,NX_DATA=65536,NX_CAP=65536,NX_INIT=8 };
static struct {
    uint32_t length;
    unsigned char magic[4];
    uint32_t entry;
    unsigned char bytes[NX_CAP];
} nx;

// A small freestanding string runtime, resolved inside the target image.
// Leave programs without these calls free of the corresponding functions.
static void nx_supply(TCCState *s,char *library,const char *name,const char *source){
    unsigned index=find_elf_sym(s->symtab,name);
    if(!index)return;
    ElfW(Sym) *sym=(ElfW(Sym) *)s->symtab->data+index;
    if(sym->st_shndx!=SHN_UNDEF)return;
    size_t used=strlen(library);
    if(used+strlen(source)>=1024)abort();
    strcpy(library+used,source);
}
static int nx_link(TCCState *s){
    unsigned used[2]={NX_INIT,0},initial=0;
    char library[1024]="";
    tcc_add_symbol(s,"__nx_mail",(void *)(NX_DATA+NX_CAP-512));
    tcc_add_symbol(s,"__nx_output",(void *)(NX_DATA+NX_CAP-48));
    tcc_add_symbol(s,"__nx_scratch",(void *)(NX_DATA+NX_CAP));
    nx_supply(s,library,"puts","extern char __nx_output[];int puts(const char *s){char *out=__nx_output;"
              "unsigned i=0;while(i<47&&s[i]){out[i]=s[i];i++;}out[i]=0;return 0;}");
    nx_supply(s,library,"memcpy","void *memcpy(void *p,const void *q,unsigned long n){"
              "char *d=p;const char *s=q;while(n--)*d++=*s++;return p;}");
    nx_supply(s,library,"memset","void *memset(void *p,int c,unsigned long n){"
              "char *d=p;while(n--)*d++=c;return p;}");
    nx_supply(s,library,"memmove","void *memmove(void *p,const void *q,unsigned long n){"
              "char *d=p;const char *s=q;if(d<s){while(n--)*d++=*s++;}"
              "else while(n){--n;d[n]=s[n];}return p;}");
    nx_supply(s,library,"strlen","unsigned long strlen(const char *p){"
              "unsigned long n=0;while(p[n])++n;return n;}");
    if(*library&&tcc_compile_string(s,library))abort();
    tcc_add_runtime(s);
    resolve_common_syms(s);
    build_got_entries(s);
    // Pack zero-fill sections last. The loader provides fresh zeroed RAM.
    for(int pass=0;pass<2;pass++)for(int i=1;i<s->nb_sections;i++){
        Section *p=s->sections[i];
        if(!(p->sh_flags&SHF_ALLOC)||(p->sh_type==SHT_NOBITS)!=pass)continue;
        int rw=!!(p->sh_flags&SHF_WRITE);
        if((rw&&(p->sh_flags&SHF_EXECINSTR))||(p->sh_flags&SHF_TLS))
            error(NULL,"Unsupported section flags");
        if(!p->sh_addralign||p->sh_addralign>NX_CAP)error(NULL,"Unsupported alignment");
        unsigned mask=p->sh_addralign-1,off=(used[rw]+mask)&~mask;
        if(off>NX_CAP||p->data_offset>NX_CAP-off)error(NULL,"x86-64 section over 64 KiB");
        p->sh_addr=(rw?NX_DATA:NX_TEXT)+off;
        used[rw]=off+p->data_offset;
        if(rw&&!pass)initial=used[1];
    }
    if(initial>NX_CAP-used[0])error(NULL,"x86-64 image over 64 KiB");
    // The last 512 bytes hold the NW1 window mailbox and puts output.
    if(used[1]>NX_CAP-512)error(NULL,"x86-64 globals exceed private data limit");
    relocate_syms(s,s->symtab,0);
    for(int i=1;i<s->nb_sections;i++){
        Section *p=s->sections[i];
        if(p->reloc)relocate_section(s,p);
    }
    relocate_plt(s);
    if(s->nb_errors)abort();
    unsigned index=find_elf_sym(s->symtab,"main");
    ElfW(Sym) *entry=(ElfW(Sym) *)s->symtab->data+index;
    addr_t start=entry->st_value;
    if(!index||ELFW(ST_TYPE)(entry->st_info)!=STT_FUNC||
       start<NX_TEXT+NX_INIT||start>=NX_TEXT+used[0])error(NULL,"Missing main function");
    for(int i=1;i<s->nb_sections;i++){
        Section *p=s->sections[i];
        if(!(p->sh_flags&SHF_ALLOC)||p->sh_type==SHT_NOBITS||!p->data_offset)continue;
        size_t off=p->sh_flags&SHF_WRITE?used[0]+p->sh_addr-NX_DATA:p->sh_addr-NX_TEXT;
        if(off>NX_CAP||p->data_offset>NX_CAP-off)abort();
        memcpy(nx.bytes+off,p->data,p->data_offset);
    }
    // NXR1 stores text end, initial data length and then, after the
    // template, one 16-bit file offset per absolute pointer (including GOT).
    memcpy(nx.bytes,"NXR1",4);
    write16le(nx.bytes+4,used[0]-1);
    write16le(nx.bytes+6,initial);
    nx.entry=0x80000000u|start;
    nx.length=used[0]+initial;
    for(int i=1;i<s->nb_sections;i++){
        Section *p=s->sections[i];
        if(!(p->sh_flags&SHF_ALLOC)||!p->reloc||p->sh_type==SHT_NOBITS)continue;
        ElfW_Rel *r;
        for_each_elem(p->reloc,0,r,ElfW_Rel){
            int type=ELFW(R_TYPE)(r->r_info);
            if(type==R_X86_64_32||type==R_X86_64_32S)
                error(NULL,"Absolute 32-bit image pointer");
            if(type!=R_X86_64_64&&type!=R_X86_64_GLOB_DAT&&type!=R_X86_64_JUMP_SLOT)continue;
            size_t off=p->sh_addr+r->r_offset;
            if(p->sh_flags&SHF_WRITE)off=used[0]+off-NX_DATA;
            if(off+8>used[0]+initial||nx.length>NX_CAP-2)
                error(NULL,"x86-64 relocations exceed 64 KiB");
            write16le(nx.bytes+nx.length,off);
            nx.length+=2;
        }
    }
    memcpy(nx.magic,"NX64",4);
    return (int)(uintptr_t)&nx;
}
