/* The first eight bytes stay in the file. Code begins at load offset 0. */
ENTRY(main)
SECTIONS {
    .code 0xfff8 : AT(0) {
        LONG(tag) LONG(0x80000000 + main - 0x10000)
        LONG(0x3152584e) SHORT(SIZEOF(.code) - 9) SHORT(SIZEOF(.initdata))
        *(.text .text.*) *(.rodata .rodata.*)
    }
    .initdata 0x20000 : AT(SIZEOF(.code)) {
        *(.data .data.*) *(.got .got.*) BYTE(0)
    }
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) }
    ASSERT(. <= 0x2fe00, "driver state overlaps mailbox")
    ASSERT(SIZEOF(.code) + SIZEOF(.initdata) <= 65544, "driver too large")
    HIDDEN(__nx_mail = 0x2fe00);
    HIDDEN(__nx_scratch = 0x30000);
    .rel.dyn : { *(.rel.dyn) }
    .rela.dyn : { *(.rela.dyn) }
    ASSERT(!SIZEOF(.rel.dyn) && !SIZEOF(.rela.dyn), "use offsets instead of initialized pointers")
    /DISCARD/ : { *(.dynamic .dynsym .dynstr .gnu.hash .hash .eh_frame* .note* .comment) }
}
