/*
 * Basalt flat-binary 32-bit entry stub (M5.3).
 *
 * This is the path used by the self-booting disk image. Unlike the Limine
 * image (which Limine hands over in long mode), here our own 512-byte boot
 * sector is in charge, so we must:
 *
 *   1. arrive in 32-bit protected mode with a flat GDT already loaded
 *   2. build identity-mapped page tables covering 0..1 GiB
 *   3. enable PAE, set EFER.LME, enable paging, far-jump to 64-bit
 *   4. zero .bss (a flat binary has no loader to do it)
 *   5. call kmain() with the SysV AMD64 ABI
 *
 * The boot sector passes the framebuffer request address in EBX.
 */

/* ---- GDT: null, 32-bit code, 32-bit data, 64-bit code, 64-bit data ---- */
.section .text.boot32, "ax", @progbits
.code32
.global boot_entry_flat
boot_entry_flat:
    cli
    cld

    /* Fix the segment registers: the boot sector left us with flat 4 GiB
     * descriptors, but CS must be reloaded through a far jump anyway. */
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss

    /* Save the framebuffer request pointer handed over in EBX. */
    movl %ebx, saved_fb_req

    /* probe A: reached the stub in 32-bit mode */
    movb $0x41, %al
    movw $0x3F8, %dx
    outb %al, %dx

    /* Load our own GDT (the boot sector's may differ). */
    lgdt gdt64_ptr

    /* Stack: static buffer in .bss, top-aligned. */
    movl $boot_stack_top_flat, %esp
    xorl %ebp, %ebp

    /* ---- clear .bss ----
     * A flat binary carries .bss in its file image only up to `filesz`; the
     * linker emits it as zeros, but relying on that is fragile, so wipe it. */
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    xorl %eax, %eax
    cmpl $0, %ecx
    je 2f
    rep stosb
2:

    /* ---- build page tables ----
     * PML4[0] -> PDPT (0x03 = present|write)
     * PDPT[0] -> PD   (0x03)
     * PD[0..511] -> 2 MiB pages with PS=1 (0x83), covering 0..1 GiB. */
    movl $pml4, %edi
    movl $0, %eax
    movl $4096, %ecx            /* 4 tables x 1024 entries = 4096 dwords (16 KiB) */
    rep stosl                   /* zero the four page tables */

    /* PML4[0] = pdpt | 0x03 */
    movl $pdpt, %eax
    orl $0x03, %eax
    movl %eax, pml4

    /* PDPT[0] = pd | 0x03 */
    movl $pd, %eax
    orl $0x03, %eax
    movl %eax, pdpt

    /* PD[i] = (i * 2 MiB) | 0x83 */
    xorl %ecx, %ecx
    movl $pd, %edi
pd_loop:
    movl %ecx, %eax
    shll $21, %eax              /* i * 2 MiB */
    orl $0x83, %eax
    movl %eax, (%edi, %ecx, 8)
    movl $0, 4(%edi, %ecx, 8)
    incl %ecx
    cmpl $512, %ecx
    jne pd_loop

    /* ---- enable long mode ---- */
    movl $pml4, %eax
    movl %eax, %cr3

    movl %cr4, %eax
    orl $0x20, %eax             /* PAE */
    movl %eax, %cr4

    movl $0xC0000080, %ecx      /* EFER */
    rdmsr
    orl $0x100, %eax            /* LME */
    wrmsr

    movl %cr0, %eax
    orl $0x80000000, %eax       /* PG */
    movl %eax, %cr0

    /* far jump into the 64-bit code segment (0x18) */
    /* probe B: paging enabled, about to enter long mode */
    movb $0x42, %al
    outb %al, %dx

    ljmp $0x18, $long_mode_entry

.code64
long_mode_entry:
    /* Reload data segments with the 64-bit data selector. */
    movw $0x20, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss

    /* Switch to a 64-bit-capable stack (same buffer, new top). */
    movabsq $boot_stack_top_flat, %rsp
    xorq %rbp, %rbp

    /* kmain(framebuffer_request *) in RDI */
    movl saved_fb_req(%rip), %edi

    /* probe C: in 64-bit long mode */
    movb $0x43, %al
    movw $0x3F8, %dx
    outb %al, %dx

    call kmain

3:  cli
    hlt
    jmp 3b

/*
 * Compatibility symbols.
 *
 * boot/limine/requests.c registers an entry-point request whose handler is
 * `boot_entry`; in the flat image Limine is not involved, but the object still
 * references the symbol, so alias it to our own entry.
 *
 * dbg_mark() is called by kmain as an early breadcrumb; here it is a no-op
 * because COM1 may not be initialised yet on this path.
 */
.global boot_entry
.set boot_entry, boot_entry_flat

.global dbg_mark
dbg_mark:
    ret

/* ---- data ---- */
.section .rodata
.align 8
gdt64:
    .quad 0x0000000000000000    /* null */
    .quad 0x00CF9A000000FFFF    /* 0x08: 32-bit code, flat 4 GiB */
    .quad 0x00CF92000000FFFF    /* 0x10: 32-bit data, flat 4 GiB */
    .quad 0x00AF9A000000FFFF    /* 0x18: 64-bit code */
    .quad 0x00CF92000000FFFF    /* 0x20: 64-bit data */
gdt64_end:

gdt64_ptr:
    .word gdt64_end - gdt64 - 1
    .quad gdt64

/* These MUST live in .data, not .bss: a flat binary only carries PROGBITS
 * sections, so anything the linker places in NOBITS (.bss) is absent from the
 * file the boot sector loads. An earlier version kept the page tables and the
 * stack in .bss, which left CR3 pointing at unmapped memory. */
.section .data
.align 16
saved_fb_req:
    .space 4

.align 4096
pml4:
    .space 4096
pdpt:
    .space 4096
pd:
    .space 4096

.align 16
boot_stack_top_flat:
    .space 16384
