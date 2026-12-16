/* Basalt - disk installer (M5.2).
 *
 * A blue-on-white full-screen wizard that writes the running kernel image to
 * a target disk. Runs as the kernel's main entry point when the image was
 * built with CONFIG_INSTALLER=y; the live image never calls into here.
 *
 * Screens:
 *   1 welcome   - what this does, Enter to continue
 *   2 target    - pick a drive (Up/Down), Enter to accept
 *   3 confirm   - show what will be written, y/N
 *   4 progress  - sector-by-sector write with a live bar
 *   5 done      - tell the user to reboot from the disk
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Run the installer wizard. Returns 0 when the user completed an install,
 * non-zero when they aborted or the screen is unusable. */
int installer_run(void);

#include <stdint.h>

/* Payload = the running kernel image, bounded by linker symbols. */
const uint8_t *ins_payload_begin(void);
uint32_t ins_payload_size(void);

/* The kernel as an ELF *file*, from the boot medium. Returns NULL when the
 * bootloader did not provide it. */
const uint8_t *kernel_elf_from_medium(void);
uint32_t kernel_elf_size(void);

#ifdef __cplusplus
}
#endif
