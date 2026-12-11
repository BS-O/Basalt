/* Basalt - IDT and exception frame (L1 HAL, x86-64). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Frame pushed by isr.S, in increasing address order. After the stub pushes
 * the vector (and either a dummy 0 or the CPU's real error code), the common
 * path saves every GPR, so rax lands at the lowest address.
 */
struct trap_frame {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rbp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t vector, err;
    uint64_t rip, cs, rflags, rsp, ss;
};

/* Build 32 exception gates from the current CS selector and lidt them.
 * Interrupts stay disabled: M2 only needs faults to talk, not IRQs. */
void idt_init(void);

/* Implemented in kernel/panic/panic.c; never returns for exceptions. */
void trap_dispatch(struct trap_frame *tf);

#ifdef __cplusplus
}
#endif
