/*
 * Link script for Basalt plugins (BSPL v1/v2).
 *
 * The payload is linked at address 0: the kernel loads it at whatever address
 * Limine chose, so all code must be position independent (RIP-relative) and
 * contain no absolute relocations. bspl_entry is kept first so its offset is
 * always 0 inside the payload (32 inside the .bpl file, after the header).
 */
ENTRY(bspl_entry)
SECTIONS
{
    . = 0;
    .text : {
        KEEP(*(.text.bspl_entry))
        *(.text .text.*)
    }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.*) }
    /DISCARD/ : {
        *(.eh_frame) *(.eh_frame_hdr) *(.comment) *(.note*)
        *(.rela.*) *(.rel.*)
    }
}
