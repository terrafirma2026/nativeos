#include "layout.h"
ENTRY(_start)
SECTIONS {
    . = ARM_IMAGE_BASE;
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
    ASSERT(__stack < ARM_DMA_BASE, "ARM64 image overlaps the DMA pool")
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
}
