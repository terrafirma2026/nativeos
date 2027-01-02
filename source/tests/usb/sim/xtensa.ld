ENTRY(_start)
SECTIONS {
  .text 0x40380000 : { *(.literal* .text*) }
  .data 0x3fc90000 : { *(.rodata* .data*) }
  .bss (NOLOAD) : { *(.bss* COMMON) }
}
