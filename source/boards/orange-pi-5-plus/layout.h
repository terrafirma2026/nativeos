#pragma once
#define ARM_CPUS 8
#define ARM_GICV3 1
#ifdef ARM_VIRT_TEST
#define ARM_RAM_BASE 0x40000000
#define ARM_IMAGE_BASE 0x40080000
#else
// RK3588 U-Boot kernel_addr_r. Leave low firmware reservations untouched.
#define ARM_RAM_BASE 0x02000000
#define ARM_IMAGE_BASE ARM_RAM_BASE
#endif
#define ARM_DMA_BASE (ARM_RAM_BASE+0x3c00000)
// Shared pool holds a 1080p scanout and two full HDMI RX raster envelopes.
#define ARM_DMA_END  (ARM_DMA_BASE+0x4000000)
#ifdef __ASSEMBLER__
.macro board_cpu dest
    mrs \dest,mpidr_el1
#ifndef ARM_VIRT_TEST
    lsr \dest,\dest,#8
#endif
    and \dest,\dest,#0xff
.endm
#endif
