/*
 * Basalt - interrupt descriptor table (L1 HAL, x86-64).
 *
 * M2 installs gates for the 32 architectural exceptions only. IRQs remain
 * disabled (the keyboard is still polled), but a #UD/#GP/#PF now produces a
 * readable panic dump instead of a silent triple fault.
 *
 * Limine leaves us in long mode with a flat code segment; we reuse whatever
 * CS selector is active rather than assuming a hard-coded GDT layout.
 */
#include "idt.h"

struct idt_entry {
    uint16_t off_lo;
    uint16_t sel;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t off_mid;
    uint32_t off_hi;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct idt_entry idt[32];
static struct idt_ptr idtp;

extern void isr0(void);  extern void isr1(void);  extern void isr2(void);  extern void isr3(void);
extern void isr4(void);  extern void isr5(void);  extern void isr6(void);  extern void isr7(void);
extern void isr8(void);  extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void); extern void isr15(void);
extern void isr16(void); extern void isr17(void); extern void isr18(void); extern void isr19(void);
extern void isr20(void); extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void); extern void isr27(void);
extern void isr28(void); extern void isr29(void); extern void isr30(void); extern void isr31(void);

static void *const stubs[32] = {
    (void *)isr0,  (void *)isr1,  (void *)isr2,  (void *)isr3,
    (void *)isr4,  (void *)isr5,  (void *)isr6,  (void *)isr7,
    (void *)isr8,  (void *)isr9,  (void *)isr10, (void *)isr11,
    (void *)isr12, (void *)isr13, (void *)isr14, (void *)isr15,
    (void *)isr16, (void *)isr17, (void *)isr18, (void *)isr19,
    (void *)isr20, (void *)isr21, (void *)isr22, (void *)isr23,
    (void *)isr24, (void *)isr25, (void *)isr26, (void *)isr27,
    (void *)isr28, (void *)isr29, (void *)isr30, (void *)isr31,
};

void idt_init(void)
{
    uint16_t cs;
    __asm__ volatile("mov %%cs, %0" : "=r"(cs));

    for (int i = 0; i < 32; i++) {
        uint64_t base = (uint64_t)(uintptr_t)stubs[i];
        idt[i].off_lo = (uint16_t)(base & 0xffff);
        idt[i].sel = cs;
        idt[i].ist = 0;
        idt[i].type_attr = 0x8e; /* present, DPL0, 64-bit interrupt gate */
        idt[i].off_mid = (uint16_t)((base >> 16) & 0xffff);
        idt[i].off_hi = (uint32_t)(base >> 32);
        idt[i].zero = 0;
    }

    idtp.limit = (uint16_t)(sizeof(idt) - 1);
    idtp.base = (uint64_t)(uintptr_t)idt;
    __asm__ volatile("lidt %0" : : "m"(idtp));
}
