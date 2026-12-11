/*
 * Basalt - panic / exception reporting (M2).
 *
 * Before M2 any kernel fault became a triple fault and a silent reboot. Now
 * every architectural exception reaches trap_dispatch(), which prints the
 * vector, the full register set, CR2/CR3 and the top of the interrupted stack,
 * then parks the CPU.
 *
 * Guard: a fault inside the panic path re-enters trap_dispatch with `panicking`
 * already set, so it halts immediately instead of looping forever.
 */
#include "panic.h"
#include "cpu/halt.h"
#include "cpu/idt.h"
#include "lib/kprintf.h"
#include <stdint.h>

static int panicking;

static const char *const vector_name[32] = {
    "#DE divide error",          "#DB debug",                 "NMI",
    "#BP breakpoint",            "#OF overflow",              "#BR bound range",
    "#UD invalid opcode",        "#NM device not available",  "#DF double fault",
    "coprocessor overrun",       "#TS invalid TSS",           "#NP segment not present",
    "#SS stack fault",           "#GP general protection",    "#PF page fault",
    "reserved",                  "#MF x87 floating point",    "#AC alignment check",
    "#MC machine check",         "#XM SIMD floating point",   "#VE virtualization",
    "#CP control protection",    "reserved",                  "reserved",
    "reserved",                  "reserved",                  "reserved",
    "reserved",                  "#HV hypervisor injection",  "#VC VMM communication",
    "#SX security",              "reserved",
};

static __attribute__((noreturn)) void halt_now(void)
{
    for (;;)
        __asm__ volatile("cli; hlt");
}

void panic(const char *msg)
{
    if (panicking) halt_now();
    panicking = 1;
    kprintf("\n*** PANIC: %s\n", msg ? msg : "(no message)");
    kprintf("System halted. Reboot required.\n");
    halt_now();
}

void trap_dispatch(struct trap_frame *tf)
{
    if (panicking) halt_now();
    panicking = 1;

    unsigned v = (unsigned)tf->vector;
    kprintf("\n*** PANIC: exception %u %s (error 0x%x)\n",
            v, v < 32 ? vector_name[v] : "unknown", (unsigned)tf->err);
    kprintf("    RIP=%lx  CS=%x  RFLAGS=%lx\n",
            (unsigned long long)tf->rip, (unsigned)tf->cs,
            (unsigned long long)tf->rflags);
    kprintf("    RSP=%lx  SS=%x\n",
            (unsigned long long)tf->rsp, (unsigned)tf->ss);

    unsigned long long cr2, cr3;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    if (v == 14)
        kprintf("    CR2=%lx  CR3=%lx\n", cr2, cr3);
    else
        kprintf("    CR3=%lx\n", cr3);

    kprintf("    RAX=%lx RBX=%lx RCX=%lx RDX=%lx\n",
            (unsigned long long)tf->rax, (unsigned long long)tf->rbx,
            (unsigned long long)tf->rcx, (unsigned long long)tf->rdx);
    kprintf("    RSI=%lx RDI=%lx RBP=%lx\n",
            (unsigned long long)tf->rsi, (unsigned long long)tf->rdi,
            (unsigned long long)tf->rbp);
    kprintf("    R8 =%lx R9 =%lx R10=%lx R11=%lx\n",
            (unsigned long long)tf->r8, (unsigned long long)tf->r9,
            (unsigned long long)tf->r10, (unsigned long long)tf->r11);
    kprintf("    R12=%lx R13=%lx R14=%lx R15=%lx\n",
            (unsigned long long)tf->r12, (unsigned long long)tf->r13,
            (unsigned long long)tf->r14, (unsigned long long)tf->r15);

    const volatile uint64_t *sp = (const volatile uint64_t *)(uintptr_t)tf->rsp;
    kprintf("    stack at RSP:\n");
    for (int i = 0; i < 8; i++)
        kprintf("      +0x%x: %lx\n", (unsigned)(i * 8),
                (unsigned long long)sp[i]);

    kprintf("\nSystem halted. Reboot required.\n");
    halt_now();
}
