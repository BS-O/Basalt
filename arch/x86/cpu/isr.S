/*
 * Basalt - exception stubs (L0, pure assembly, x86-64).
 *
 * Each vector lands here, normalises the frame to
 *
 *     [vector][err][rip][cs][rflags][rsp][ss]
 *
 * and jumps to the common path, which saves all GPRs and calls the C
 * dispatcher with a struct trap_frame pointer.
 *
 * Vectors 8, 10-14, 17, 21, 29, 30 already push an error code; the others get
 * a dummy 0 so the frame layout is uniform.
 */

.section .text, "ax", @progbits

.macro ISR_NOERR num
    .global isr\num
isr\num:
    pushq $0
    pushq $\num
    jmp   isr_common
.endm

.macro ISR_ERR num
    .global isr\num
isr\num:
    pushq $\num
    jmp   isr_common
.endm

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR   21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

isr_common:
    /* Save GPRs so that rax is at the lowest address (struct trap_frame). */
    pushq %r15
    pushq %r14
    pushq %r13
    pushq %r12
    pushq %r11
    pushq %r10
    pushq %r9
    pushq %r8
    pushq %rbp
    pushq %rdi
    pushq %rsi
    pushq %rdx
    pushq %rcx
    pushq %rbx
    pushq %rax

    cld
    movq  %rsp, %rdi
    call  trap_dispatch

    /* Unreachable for real faults (panic halts), kept for completeness. */
    popq %rax
    popq %rbx
    popq %rcx
    popq %rdx
    popq %rsi
    popq %rdi
    popq %rbp
    popq %r8
    popq %r9
    popq %r10
    popq %r11
    popq %r12
    popq %r13
    popq %r14
    popq %r15
    addq $16, %rsp      /* vector + error code */
    iretq
