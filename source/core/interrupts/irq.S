# 64-bit interrupt stubs. Network, screen and storage stay in the foreground.
#include "vectors.h"
#include "wake.h"
.text
.globl gpu_vector,wifi_vector,audio_vector,usb_vector,nv_vector,clock_vector,ether_vector,other_vector,spurious_vector
.macro timer_stamp
    lfence
    rdtsc
    lfence
    shlq $32,%rdx
    orq %rdx,%rax
.endm
clock_vector:
    cmpw $IRQ_MEASURE,irq_scope(%rip)
    jae .Lmeasure
    incq clock_irqs(%rip)
    cmpl $0,timers+TIMER_DIRECT_COUNT(%rip)
    je .Leoi
    # Only timestamped paths need the RDTSC registers.
    push %rax
    push %rdx
    timer_stamp
    jmp .Ldirect
.Lmeasure:
    push %rax
    push %rdx
    timer_stamp
    movq %rax,irq_stamp(%rip)
    movq clock_irqs(%rip),%rdx
    incq %rdx
    movq %rdx,clock_irqs(%rip)
    cmpb $0,irq_scope+1(%rip)
    jne .Lcallback
    movb $IRQ_STAMPED,irq_scope(%rip)  # first timer in this wait only
    jmp .Lcheck_direct
.Lcallback:
    # Publish the sequence with the stamp. Leave the wait state intact.
    movq %rdx,irq_sequence(%rip)
.Lcheck_direct:
    cmpl $0,timers+TIMER_DIRECT_COUNT(%rip)
    jne .Ldirect
    pop %rdx
    pop %rax
    jmp .Leoi
.Ldirect:
    push %rcx
    irq_save eoi=1
    movq %rax,%rdi
    call clock_direct
    irq_restore eoi=1
    jmp .Lack
# Device vectors share one priority class. Keep their in-service bit
# until IF is clear again. Only the higher clock class may nest here.
.macro device name, mask=0
\name\()_vector:
    sti
#ifdef NATIVE_TRACE
    .ifc \name,nv
    cmpl $0,trace_nv_armed(%rip)
    je 1f
    push %rax
    push %rdx
    timer_stamp
    movq %rax,trace_nv_stamp(%rip)
    pop %rdx
    pop %rax
1:
    .endif
#endif
    incq \name\()_irqs(%rip)
    .if \mask
    orl $\mask,io_notices(%rip)
    .endif
    jmp .Ldefer
.endm
.globl worker_vector
device worker,WAKE_REPLIES
device wifi,(1<<WAKE_WIFI)
device gpu,(1<<WAKE_GPU)
device audio
.macro xhost name, route
.globl \name
\name:
    sti
    incl usb_notices+4*\route(%rip)
    incq usb_irqs(%rip)
    jmp .Ldefer
.endm
xhost usb_vector,0
xhost usb_second_vector,1
xhost usb_shared_vector,2
device nv,WAKE_STORAGE
.globl module_vectors
# One bit per dedicated BSP vector. Equal priority prevents nested writers.
.balign 16
module_vectors:
.set channel,0
.rept MODULE_VECTORS
    sti
    orl $(1<<channel),module_pending(%rip)
    jmp .Ldefer
    .balign 16
    .set channel,channel+1
.endr
.globl ps_vector
ps_vector:
    irq_save
    call ps_capture
    irq_restore
    jmp .Ldefer
.globl intx_vector
intx_vector:
    pin_dispatch intx_bsp, intx_dispatch
    jz .Leoi
    jmp .Ldefer
other_vector:
    incq other_irqs(%rip)
    jmp .Leoi
ether_vector:
    sti
    incq ether_irqs(%rip)
#ifdef NATIVE_VM_TEST
    # The instrumented VM keeps this window open for a real timer IRQ.
    # Record success before EOI, never after returning to the test.
    cmpl $1,vm_nest(%rip)
    jne .Ldefer
    push %rcx
    push %rax
    movq clock_irqs(%rip),%rax
    movl $1000000,%ecx
.Lprobe:
    cmpq clock_irqs(%rip),%rax
    jne .Lnested
    pause
    loop .Lprobe
    jmp .Lendprobe
.Lnested:
    movl $2,vm_nest(%rip)
.Lendprobe:
    pop %rax
    pop %rcx
#endif
.Ldefer:
    movl $1,device_pending(%rip)
    cmpb $0,irq_scope(%rip)
    jne .Lmasked
    incq foreground_irqs(%rip)
.Lmasked:
    cli
.Leoi:
    apic_eoi wide_apic
    iretq
.Lack:
    apic_eoi wide_apic,saved=1
    pop %rcx
    pop %rdx
    pop %rax
spurious_vector:
    iretq
#include "../../apps/x64/transition.S"
.section .note.GNU-stack,"",@progbits
