#include "../interrupts/vectors.h"
#include "page.h"
# Interrupts can land inside C with any register values and a high stack.
# Resolve this AP's page from RIP. No vector state is touched by these stubs.
.org speed_start+AP_CLOCK_STUB
    incl .Lpage+AP_TIMER_COUNT(%rip)
    cmpl $1,.Lpage+AP_TIMER_COUNT(%rip)
    je .Lclock_ready
    jmp .Lworker_timer
.org speed_start+AP_EOI_STUB
.Lap_eoi:
    push %rax
    push %rcx
    push %rdx
.Lack_clock:
    apic_eoi .Lpage+AP_X2APIC
    pop %rdx
    pop %rcx
    pop %rax
.org speed_start+AP_SPURIOUS_STUB,0x90
    iretq
.org speed_start+AP_QUEUE_STUB
    # Only the higher-priority timer may nest before the queue EOI.
    sti
    incl .Lpage+AP_QUEUE_IRQ(%rip)
    cli
    jmp .Lap_eoi
# A published reply wakes the boot core. Never spin on a busy ICR.
# The absolute request timeout remains armed if delivery is unavailable.
.Lnotify:
    movl AP_BSP_ID(%rsi),%edx
    cmpl $0,AP_X2APIC(%rsi)
    je .Lnotify_mmio
    movl $0x830,%ecx
    movl $VECTOR_WORKER,%eax
    mfence
    lfence
    wrmsr
    ret
.Lnotify_mmio:
    movl $0xfee00300,%ecx
    testl $0x1000,(%rcx)
    jnz .Lnotify_done
    shll $24,%edx
    movl %edx,16(%rcx)
    movl $VECTOR_WORKER,(%rcx)
.Lnotify_done:
    ret
.org speed_start+AP_INTX_STUB
    pin_dispatch .Lpage+AP_INTX_HEAD, *.Lpage+AP_INTX_FN(%rip)
    jz .Lap_eoi
    incl .Lpage+AP_QUEUE_IRQ(%rip)
    jmp .Lap_eoi
.Lworker_timer:
    cmpl $0,.Lpage+JOB_PRIVATE+16+TIMER_DIRECT_COUNT(%rip)
    je .Lap_eoi
    irq_save
    leaq .Lpage(%rip),%rdi
    call *.Lpage+AP_TIMER_FN(%rip)
    irq_restore
    jmp .Lap_eoi
# The first one-shot proves that this AP can accept timed work. Its
# setup acknowledgement may already have reached the boot processor.
.Lclock_ready:
    push %rax
    push %rcx
    push %rdx
    push %rsi
    leaq .Lpage(%rip),%rsi
    call .Lnotify
    pop %rsi
    jmp .Lack_clock
