.section .multiboot,"a"
.balign 8
header:
.long 0xe85250d6,0,end-header,-(0xe85250d6+end-header)
.short 5,0
.long 20,0,0,32
.balign 8
.short 0,0
.long 8
end:
.text
.code32
.global _start
_start:
    cli
    cld
    cmpl $0x36d76289,%eax
    jne error
    lgdt descriptor
    ljmp $8,$flat
flat:
    mov $16,%eax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov $stack_top,%esp
    mov %ebx,%ebp
#ifdef __x86_64__
    mov $1,%eax
    cpuid
    test $(1<<26),%edx
    jz nosse
    mov %cr0,%eax
    and $~12,%eax
    or $2,%eax
    mov %eax,%cr0
    mov %cr4,%eax
    or $0x620,%eax
    mov %eax,%cr4
    fninit
    mov $tables,%edi
    xor %eax,%eax
    mov $6144,%ecx
    rep stosl
    movl $(tables+4096+3),tables
    mov $(tables+4096),%edi
    mov $(tables+8192+3),%eax
    mov $4,%ecx
1:  mov %eax,(%edi)
    add $4096,%eax
    add $8,%edi
    loop 1b
    mov $(tables+8192),%edi
    mov $0x83,%eax
    mov $2048,%ecx
2:  mov %eax,(%edi)
    add $0x200000,%eax
    add $8,%edi
    loop 2b
    mov $tables,%eax
    mov %eax,%cr3
    mov $0xc0000080,%ecx
    rdmsr
    or $256,%eax
    wrmsr
    mov %cr0,%eax
    or $0x80000000,%eax
    mov %eax,%cr0
    ljmp $24,$long_entry
.code64
long_entry:
    mov $stack_top,%esp
    mov %ebp,%edi
#else
    sub $12,%esp
    push %ebp
#endif
    call multiboot_main
.code32
error:
    mov $69,%al
    jmp 3f
nosse:
    mov $83,%al
3:  outb %al,$0xe9
    hlt
    jmp 3b
.balign 8
gdt:
    .quad 0,0xcf9a000000ffff,0xcf92000000ffff,0xaf9a000000ffff
descriptor:
    .short 31
    .long gdt
.bss
.balign 4096
#ifdef __x86_64__
.global tables
tables: .skip 24576
#endif
.skip 262144
stack_top:
.section .note.GNU-stack,"",@progbits
