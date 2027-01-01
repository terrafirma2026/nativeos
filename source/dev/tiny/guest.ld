ENTRY(guest)
SECTIONS {
  . = 0x1000;
  .text : { *(.text.guest) *(.text*) }
  .rodata : { *(.rodata*) *(.srodata*) }
  .data : { *(.data*) *(.sdata*) }
  .bss : { *(.bss*) *(.sbss*) *(COMMON) }
  heap_start = ALIGN(16);
  /* Floating point is outside this guest profile. */
  __extendsftf2 = abort;
  __extenddftf2 = abort;
  __floatunditf = abort;
  __netf2 = abort;
  __floatunsitf = abort;
  __fixunstfdi = abort;
  __trunctfsf2 = abort;
  __trunctfdf2 = abort;
  __addtf3 = abort;
  __subtf3 = abort;
  __multf3 = abort;
  __divtf3 = abort;
  __floatunsidf = abort;
  __muldf3 = abort;
  __adddf3 = abort;
  ldexp = abort;
  __truncdfsf2 = abort;
  strtof = abort;
  strtold = abort;
  strtod = abort;
  /DISCARD/ : { *(.comment) *(.riscv.attributes) }
}
