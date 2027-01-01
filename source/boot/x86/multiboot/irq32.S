.text
.macro gate name, irq
.global \name
\name:
    pushal
    cld
    mov %esp,%ebp
    and $-16,%esp
    sub $12,%esp
    push $\irq
    call pc_irq
    mov %ebp,%esp
    popal
    iret
.endm
gate keyboard_irq,1
gate mouse_irq,12
gate timer_irq,0
gate rtc_irq,8
gate usb_irq,16
gate usb_second_irq,21
gate usb_shared_irq,22
gate disk_irq,17
gate audio_irq,18
gate ether_irq,19
gate wifi_irq,20
.global pc_spurious
pc_spurious:
    iret
.global io_switch
io_switch:
    mov 4(%esp),%eax
    push %ebx
    push %ebp
    push %edi
    push %esi
    mov (%eax),%edx
    mov %esp,(%eax)
    mov %edx,%esp
    pop %esi
    pop %edi
    pop %ebp
    pop %ebx
    ret
.section .note.GNU-stack,"",@progbits
