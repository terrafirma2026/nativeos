#pragma once
// Pi firmware enters at 0x80000. Keep the uncached DMA pool below 64 MiB.
#define ARM_RAM_BASE 0
#define ARM_IMAGE_BASE 0x80000
#define ARM_DMA_BASE 0x3c00000
#define ARM_DMA_END 0x4000000
#define ARM_CPUS 4
#ifdef __ASSEMBLER__
.macro board_cpu dest
    mrs \dest,mpidr_el1
    and \dest,\dest,#0xffffff
.endm
#endif
