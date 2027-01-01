ENTRY(_start)
SECTIONS {
    . = 0x80000;
    .text : { KEEP(*(.text.entry)) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss (NOLOAD) : ALIGN(4096) {
        __zero = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(16);
        __end = .;
        . += 0x80000;
        __stack = .;
    }
    ASSERT(__stack < 0x3c00000, "NativeOS Pi image exceeds its low memory range")
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
}
