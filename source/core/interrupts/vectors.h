// The upper nibble selects the APIC priority class. The local timer
// outranks devices. Device handlers cannot preempt each other.
#ifndef NATIVE_VECTORS_H
#define NATIVE_VECTORS_H
#define VECTOR_CLOCK 0xf0
#define TIMER_DIRECT_COUNT 48
#define VECTOR_MODULE 0xeb
#define MODULE_VECTORS (VECTOR_CLOCK-VECTOR_MODULE)
// Low byte of irq_scope. The timer stamps states >= IRQ_MEASURE.
// A nonzero high byte enables every timer, including foreground IRQs.
#define IRQ_IDLE 1
#define IRQ_STAMPED 2
#define IRQ_MEASURE 3
#define VECTOR_WORKER 0xe6
#define VECTOR_QUEUE 0xe7
#define VECTOR_INTX 0xe8
#define VECTOR_GPU 0xea
#define VECTOR_PS2 0xe9
#define VECTOR_WIFI 0xe5
#define VECTOR_AUDIO 0xe4
// The worker NVMe queue vector is free on the boot CPU.
#define VECTOR_USB 0xe3
#define VECTOR_USB_SECOND 0xe0
#define VECTOR_USB_SHARED VECTOR_QUEUE
#define VECTOR_NV 0xe2
#define VECTOR_ETHER 0xe1
#define VECTOR_SPURIOUS 0xff
#ifdef __ASSEMBLER__
# The long-mode interrupt frame leaves RSP 8 bytes off a call boundary.
# Save the nine volatile integer registers. The leaf never uses SIMD.
.macro irq_save eoi=0
    .if !\eoi
    push %rax
    push %rcx
    push %rdx
    .endif
    push %rdi
    push %rsi
    push %r8
    push %r9
    push %r10
    push %r11
    cld
.endm
.macro irq_restore eoi=0
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rsi
    pop %rdi
    .if !\eoi
    pop %rdx
    pop %rcx
    pop %rax
    .endif
.endm
.macro pin_dispatch head, target
    irq_save
    movq \head(%rip),%rdi
    sti
    call \target
    cli
    testl %eax,%eax
    irq_restore
.endm
// The MMIO EOI uses no registers. Address-size 32 zero-extends the
// APIC address. Only the x2APIC MSR needs three scratch registers.
.macro apic_eoi mode, saved=0
    cmpl $0,\mode(%rip)
    jne 1f
    addr32 movl $0,0xfee000b0
    jmp 2f
1:
    .if !\saved
    push %rax
    push %rcx
    push %rdx
    .endif
    movl $0x80b,%ecx
    xorl %eax,%eax
    xorl %edx,%edx
    wrmsr
    .if !\saved
    pop %rdx
    pop %rcx
    pop %rax
    .endif
2:
.endm
#endif
#endif
