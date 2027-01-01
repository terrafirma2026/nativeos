# One SIPI page per idle sibling. No shared stack or firmware calls.
# Page-relative offsets are identical on all APs. The BSP fills in
# the GDTR and far pointer before leaving firmware. Each local timer has a private 64-bit IDT.
#include "../interrupts/vectors.h"
#include "page.h"
.text
.balign 16
.global speed_start,speed_end
.code16
speed_start:
.Lpage:
    cli
    cld
    mov %cs,%ax
    mov %ax,%ds
    movzwl %ax,%esi
    shll $4,%esi
    lgdtl AP_GDTR
    mov %cr0,%eax
    andl $0x9fffffff,%eax
    orl $1,%eax
    mov %eax,%cr0
    ljmpl *AP_FAR32
.org speed_start+AP_ENTRY32
.code32
    movw $16,%ax
    movw %ax,%ds
    movw %ax,%es
    movw %ax,%ss
    leal 4096(%esi),%esp
    movl $1,%eax
    cpuid
    shrl $24,%ebx
    cmpl %ebx,AP_EXPECTED_ID(%esi)
    jne .Labort
    mov %ebx,AP_ID(%esi)
    call .Lpat
    # The low root maps the boot CPU address space. Enable PAE,
    # OSFXSR and OSXMMEXCPT before entering the shared x86-64 image.
    movl %cr4,%eax
    orl $0x620,%eax
    movl %eax,%cr4
    movl AP_PML4(%esi),%eax
    movl %eax,%cr3
    movl $0xc0000080,%ecx
    rdmsr
    orl $0x100,%eax
    orl AP_NX(%esi),%eax
    wrmsr
    movl %cr0,%eax
    andl $-13,%eax
    orl $0x80010022,%eax
    movl %eax,%cr0
    ljmpl *AP_FAR64(%esi)
.Labort:
    hlt
    jmp .Labort
# Set the same PAT as the BSP before any worker can run. Paging is
# disabled on the secondary processors, so no translations are live.
.Lpat:
    movl AP_PAT(%esi),%eax
    movl (AP_PAT+4)(%esi),%edx
    movl %eax,%ecx
    orl %edx,%ecx
    jz .Lpat_done
    movl $0x277,%ecx
    wrmsr
    rdmsr
    cmpl AP_PAT(%esi),%eax
    jne .Labort
    cmpl (AP_PAT+4)(%esi),%edx
    jne .Labort
.Lpat_done:
    ret
.org speed_start+AP_GDTR
    .word 31
    .long 0
.org speed_start+AP_FAR32
    .long 0
    .word 8
.org speed_start+AP_GDT
    .quad 0
    .quad 0x00cf9b000000ffff
    .quad 0x00cf93000000ffff
    .quad 0x00af9b000000ffff
.org speed_start+AP_ENTRY64
.code64
    movl %esi,%r12d
    movq AP_ROOT(%r12),%rax
    movl AP_PML4(%r12),%ecx
    cmpq %rcx,%rax
    je .Lroot_ready
    movq %rax,%cr3
.Lroot_ready:
#ifdef NATIVE_VM_TEST
    movq %cr3,%rax
    movq %rax,AP_ROOT(%r12)
#endif
    movq AP_STACK(%r12),%rsp
    movq %r12,%rdi
    call *AP_ENTER(%r12)
    xorl %r15d,%r15d
.Lapply:
    # Preserve the exact version across the call even if a new request
    # arrives. Zero means the requested ratio could not be confirmed.
    movl AP_SPEED(%r12),%ebp
    movl AP_SPEED_MODE(%r12),%edi
    movzbl %bpl,%esi
    movl $1,%edx
    call *AP_REQUEST(%r12)
    movq %r12,%rsi
    movl %eax,AP_RATIO(%rsi)
    movl %ebp,AP_ACK(%rsi)
    movl AP_QUEUE_DONE(%rsi),%ebx
    call .Lnotify
.Lwork:
    # One snapshot covers both timer and device IRQs across worker_step.
    movq AP_TIMER_COUNT(%rsi),%r14
    movq %r12,%rdi
    call *AP_STEP(%r12)
    movq %r12,%rsi
    cmpl JOB_ACK(%rsi),%r15d
    jne .Lreply
    cmpl AP_QUEUE_DONE(%rsi),%ebx
    je .Lcheck_speed
.Lreply:
    movl AP_QUEUE_DONE(%rsi),%ebx
    movl JOB_ACK(%rsi),%r15d
    pushq %rax
    call .Lnotify
    popq %rax
.Lcheck_speed:
    cmpl %ebp,AP_SPEED(%rsi)
    jne .Lapply
    # worker_step stays runnable for a job or any queued local deadline.
    # Still accept a speed change before starting the next turn.
    test %eax,%eax
    jne .Lwork
    # Stay interruptible. Cache the acknowledged words in registers so
    # an idle pass only reads the producer line, never a device ring.
    movl %r15d,%r13d
    shlq $32,%r13
    orq %rbp,%r13
    movl AP_QUEUE_ACK(%rsi),%edx
.Lidle:
    cmpq %r13,AP_SPEED(%rsi)
    jne .Lcommand
    cmpl %edx,AP_QUEUE_REQ(%rsi)
    jne .Lwork
    cmpq %r14,AP_TIMER_COUNT(%rsi)
    jne .Lwork
    pause
    jmp .Lidle
.Lcommand:
    cmpl %ebp,AP_SPEED(%rsi)
    jne .Lapply
    jmp .Lwork
#include "apclock.S"
speed_end:
.section .note.GNU-stack,"",@progbits
