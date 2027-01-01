ENTRY(_start)
SECTIONS {
  . = 0x200000;
  .text : { KEEP(*(.multiboot)) *(.text*) }
  .rodata : { *(.rodata*) }
  . = ALIGN(4096);
  .data : { *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
  image_end = ALIGN(4096);
  /DISCARD/ : { *(.eh_frame*) *(.comment) *(.note*) }
}
