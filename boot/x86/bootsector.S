/*
 * Basalt flat-image boot sector (M5.3).
 *
 * 512 bytes at LBA 0, ending with 0x55AA. The kernel follows at LBA 1 as a
 * flat binary built from linker/flat-kernel.ld.
 *
 * Flow:
 *   BIOS loads us at 0x7C00 in 16-bit real mode
 *     -> set up segments and stack, save DL (boot drive)
 *     -> read KERNEL_SECTORS sectors from LBA 1 into 0x10000 using
 *        INT 13h AH=42h (extended read)
 *     -> enable A20 (fast gate, port 0x92)
 *     -> load flat GDT, set CR0.PE, far-jump to 32-bit protected mode
 *     -> copy the low buffer to 0x100000 and jump there
 *
 * KERNEL_SECTORS is supplied by the build (-defsym).
 */

.code16
.section .bootsector, "ax", @progbits
.global boot_sector_start

boot_sector_start:
    jmp     start
    nop

    /* Raw sector: no BPB. The jump above lands right here (offset 3). The
     * original version placed `.org 0x3E` before `start`, which left the
     * target one byte off and made the CPU execute data. */

start:
    cli
    /* BIOS transfers control with CS:IP = 0000:7C00, so CS is 0, not 0x7C0 -
     * copying CS into DS would make lodsb read the low interrupt table
     * (garbage on screen). Set DS/ES explicitly to 0x07C0 so that a 16-bit
     * offset addresses our own sector, then normalise CS with a far jump. */
    movw    $0x07C0, %ax
    movw    %ax, %ds
    movw    %ax, %es
    xorw    %ax, %ax
    movw    %ax, %ss
    movw    $0x7C00, %sp
    sti
    cld

    /* make CS match DS so all our labels resolve inside 0x7C0 */
    ljmp    $0x07C0, $1f
1:
    movb    %dl, boot_drive

    movw    $msg_loading, %si
    call    puts16

    /* Destination: 0x1000:0000 == physical 0x10000. */
    movw    $0x1000, %bx        /* DAP offset */
    movw    $0x1000, %ax
    movw    %ax, %es
    xorw    %bx, %bx            /* read into ES:0000 */

    movw    $KERNEL_SECTORS, %cx
    movl    $1, dap_lba

read_loop:
    movw    $dap, %si
    movb    $0x42, %ah
    movb    boot_drive, %dl
    int     $0x13
    jc      read_error

    /* next sector, next 512-byte slot in the segment */
    incl    dap_lba
    movw    %es, %ax
    addw    $0x20, %ax          /* 512 bytes = 32 paragraphs */
    movw    %ax, %es
    loop    read_loop

    movw    $msg_ok, %si
    call    puts16

    /* ---- A20 fast gate ---- */
    inb     $0x92, %al
    orb     $0x02, %al
    andb    $0xFE, %al
    outb    %al, $0x92

    /* ---- protected mode ---- */
    cli
    lgdt    gdt_ptr16
    movl    %cr0, %eax
    orl     $0x00000001, %eax
    movl    %eax, %cr0
    /* The far jump target must be a LINEAR address. `pm_entry` is a section
     * offset relative to the boot sector, so add the 0x7C00 load address. */
    ljmp    $0x08, $(pm_entry + 0x7C00)

/* print NUL-terminated string at DS:SI using BIOS teletype */
puts16:
    lodsb
    testb   %al, %al
    jz      puts16_done
    movb    $0x0E, %ah
    movb    $0x00, %bh
    int     $0x10
    jmp     puts16
puts16_done:
    ret

read_error:
    movw    $msg_err, %si
    call    puts16
halt16:
    cli
    hlt
    jmp     halt16

msg_loading: .asciz "Loading BasaltCore"
msg_ok:      .asciz "... ok\r\n"
msg_err:     .asciz " read error\r\n"

boot_drive:  .byte 0

    .align 4
dap:
    .byte 0x10                  /* DAP size */
    .byte 0x00                  /* reserved */
    .word 0x0001                /* sector count */
    .word 0x0000                /* buffer offset */
    .word 0x1000                /* buffer segment, rewritten in place */
dap_lba:
    .quad 0x0000000000000001    /* LBA, incremented per read */

    .align 8
gdt:
    .quad 0x0000000000000000
    .quad 0x00CF9A000000FFFF    /* 0x08: 32-bit code, flat */
    .quad 0x00CF92000000FFFF    /* 0x10: 32-bit data, flat */
gdt_end:
gdt_ptr16:
    .word gdt_end - gdt - 1
    /* LGDT takes a *linear* address for the GDT base, but `gdt` is only a
     * segment-relative offset here (DS = 0x07C0). Adding the load address
     * 0x7C00 yields the correct linear address 0x7CE1. */
    .long gdt + 0x7C00

/* ---- 32-bit continuation ---- */
.code32
pm_entry:
    movw    $0x10, %ax
    movw    %ax, %ds
    movw    %ax, %es
    movw    %ax, %fs
    movw    %ax, %gs
    movw    %ax, %ss
    movl    $0x7C00, %esp

    /* Copy KERNEL_SECTORS * 512 bytes from 0x10000 to 0x100000. */
    movl    $0x10000, %esi
    movl    $0x00100000, %edi
    movl    $KERNEL_DWORDS, %ecx                /* KERNEL_SECTORS * 128 */
    rep movsl

    movl    $0x00100000, %eax
    jmp     *%eax

    /* Pad the sector to 510 bytes and stamp the boot signature. */
.org 510
    .word 0xAA55
