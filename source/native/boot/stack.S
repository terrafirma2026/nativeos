# SysV x86-64. Enter the network executor on its own page-aligned stack.
.text
.globl on_stack
.type on_stack,@function
on_stack:
    push %r12
    mov %rsp,%r12
    mov %rcx,%rsp
    call network_run
    mov %r12,%rsp
    pop %r12
    ret

# Cooperative call boundary. The caller already owns an ABI-aligned stack.
# SysV caller-saved GP and vector registers belong to the compiler. The
# shared core keeps one FP control mode throughout Native execution.
.globl io_switch
.type io_switch,@function
io_switch:
    push %rbx
    push %rbp
    push %r12
    push %r13
    push %r14
    push %r15
    mov (%rdi),%rax
    mov %rsp,(%rdi)
    mov %rax,%rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbp
    pop %rbx
    ret
.size io_switch,.-io_switch
.section .note.GNU-stack,"",@progbits
