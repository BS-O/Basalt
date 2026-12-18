/* Basalt - PS/2 keyboard driver (M1/M2/M3): polled scancode set 1 -> keys. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Non-ASCII keys returned by kbd_getchar(), above the 0x10ff range so they can
 * never collide with an ASCII character. */
#define KBD_KEY_UP    0x100
#define KBD_KEY_DOWN  0x101
#define KBD_KEY_LEFT  0x102
#define KBD_KEY_RIGHT 0x103
#define KBD_KEY_HOME  0x104
#define KBD_KEY_END   0x105
#define KBD_KEY_DEL   0x106
#define KBD_KEY_PGUP  0x108
#define KBD_KEY_PGDN  0x109
#define KBD_KEY_F10   0x10a
#define KBD_KEY_F2    0x10b
#define KBD_KEY_F1    0x10c
#define KBD_KEY_F3    0x10d
#define KBD_KEY_F4    0x10e
#define KBD_KEY_F5    0x10f
#define KBD_KEY_F6    0x110
#define KBD_KEY_F7    0x111

/* Initialize the PS/2 controller (flush, enable port 1). */
void kbd_init(void);

/* Block until a key is available. Returns an ASCII code, or one of the
 * KBD_KEY_* values. Enter=10, Backspace=8, Tab=9. */
int kbd_getchar(void);

/* Non-blocking: return the next key, or 0 when no key is pending.
 * Used by the TUI event loop, which must keep redrawing while idle. */
int kbd_poll(void);

#ifdef __cplusplus
}
#endif
