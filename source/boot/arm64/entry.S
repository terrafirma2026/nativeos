// Firmware passes the flattened device tree in x0. All native code runs at EL1.
#include "layout.h"
.section .text.entry,"ax"
.global _start
_start:
    b start
    .long 0
    .quad ARM_IMAGE_BASE - ARM_RAM_BASE
    .quad ARM_DMA_END - ARM_IMAGE_BASE
    .quad 8
    .space 24
    .ascii "ARM\x64"
    .long 0
start:
    msr daifset,#15
    board_cpu x3
    cbnz x3,park
    b setup_el
.global arm_secondary
arm_secondary:
    msr daifset,#15
    board_cpu x3
    cbz x3,park
    cmp x3,#ARM_CPUS
    b.hs park
setup_el:
#ifdef ARM_GICV3
    // Stop before touching ICC registers when firmware selects the wrong image.
    mrs x1,id_aa64pfr0_el1
    ubfx x1,x1,#24,#4
    cbz x1,park
#endif
    mrs x1,CurrentEL
    cmp x1,#8
    b.ne el1
    mov x1,#(1<<31)
    msr hcr_el2,x1
#ifdef ARM_GICV3
    // Let EL1 use the GIC system register interface.
    mrs x1,icc_sre_el2
    orr x1,x1,#15
    msr icc_sre_el2,x1
    isb
#endif
    mov x1,#0x33ff
    msr cptr_el2,x1
    mov x1,#3
    msr cnthctl_el2,x1
    msr cntvoff_el2,xzr
    mov x1,#0x3c5
    msr spsr_el2,x1
    adr x1,el1
    msr elr_el2,x1
    eret
el1:
    msr spsel,#1
    adr x1,vectors
    msr vbar_el1,x1
    isb
    cbz x3,primary
    ldr x1,=arm_stacks
    add x1,x1,x3,lsl #14
    mov sp,x1
    mov x0,x3
    bl arm_worker
    b park
primary:
    // Advanced SIMD is used only by the foreground pixel kernels.
    mrs x1,cpacr_el1
    orr x1,x1,#(3<<20)
    msr cpacr_el1,x1
    isb
    ldr x1,=__stack
    mov sp,x1
    ldr x1,=__zero
    ldr x2,=__end
1:  stp xzr,xzr,[x1],#16
    cmp x1,x2
    b.lo 1b
    bl arm_main
park:
    wfe
    b park
.balign 2048
vectors:
.rept 4
    b park
    .balign 128
    b irq
    .balign 128
    b park
    .balign 128
    b park
    .balign 128
.endr
// AAPCS64. C is compiled with general registers only.
irq:
    sub sp,sp,#160
    stp x0,x1,[sp]
    stp x2,x3,[sp,#16]
    stp x4,x5,[sp,#32]
    stp x6,x7,[sp,#48]
    stp x8,x9,[sp,#64]
    stp x10,x11,[sp,#80]
    stp x12,x13,[sp,#96]
    stp x14,x15,[sp,#112]
    stp x16,x17,[sp,#128]
    stp x18,x30,[sp,#144]
    bl arm_irq
    ldp x18,x30,[sp,#144]
    ldp x16,x17,[sp,#128]
    ldp x14,x15,[sp,#112]
    ldp x12,x13,[sp,#96]
    ldp x10,x11,[sp,#80]
    ldp x8,x9,[sp,#64]
    ldp x6,x7,[sp,#48]
    ldp x4,x5,[sp,#32]
    ldp x2,x3,[sp,#16]
    ldp x0,x1,[sp]
    add sp,sp,#160
    eret

// Exchange a parked I/O stack with the current one. Pixel kernels never switch stacks.
.global io_switch
io_switch:
    stp x19,x20,[sp,#-96]!
    stp x21,x22,[sp,#16]
    stp x23,x24,[sp,#32]
    stp x25,x26,[sp,#48]
    stp x27,x28,[sp,#64]
    stp x29,x30,[sp,#80]
    ldr x1,[x0]
    mov x2,sp
    str x2,[x0]
    mov sp,x1
    ldp x21,x22,[sp,#16]
    ldp x23,x24,[sp,#32]
    ldp x25,x26,[sp,#48]
    ldp x27,x28,[sp,#64]
    ldp x29,x30,[sp,#80]
    ldp x19,x20,[sp],#96
    ret
