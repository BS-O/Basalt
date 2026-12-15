/*
 * Basalt flat-binary kernel linker script (M5.3).
 *
 * The disk installer (M5.3) writes a *self-booting* image: its own 512-byte
 * boot sector loads this kernel from LBA 1 onwards into physical 0x100000 and
 * jumps to it in 32-bit protected mode. That rules out the higher-half layout
 * used by the Limine image, so this script links everything at 1 MiB with
 * VMA == LMA.
 *
 * Because the boot sector arrives in 32-bit protected mode, the entry stub
 * differs too: see boot/x86/entry32_flat.S.
 */

OUTPUT_FORMAT(elf64-x86-64)
ENTRY(boot_entry_flat)

KERNEL_BASE = 0x00100000;

SECTIONS
{
    . = KERNEL_BASE;
    __kernel_start = .;

    .text : ALIGN(16) {
        KEEP(*(.text.boot32))
        *(.text .text.*)
    }

    .rodata : ALIGN(16) {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(16) {
        *(.data .data.*)
    }

    /* .bss must be zeroed at runtime by the entry stub: a flat binary has no
     * loader to do it for us. The stub records where it starts via these
     * symbols. */
    __bss_start = .;
    .bss : ALIGN(16) {
        *(.bss .bss.*)
        *(COMMON)
    }
    __bss_end = .;

    __kernel_end = .;

    /DISCARD/ : {
        *(.comment)
        *(.note .note.*)
        *(.eh_frame .eh_frame.*)
    }
}
