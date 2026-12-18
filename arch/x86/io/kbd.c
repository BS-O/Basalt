/*
 * Basalt - PS/2 keyboard driver (M1/M2/M3).
 * Polled scancode set 1 translation, enough for the framebuffer shell.
 * 0x60 data / 0x64 status, i8042 semantics.
 *
 * M2 added the 0xE0 prefix so arrows/Home/End/Delete reach the shell.
 * M3 adds Ctrl (readline-style editing), fixes Caps Lock state, and keeps
 * interrupts disabled: the shell still polls with pause.
 */
#include "kbd.h"
#include "io.h"

#define KBD_DATA 0x60
#define KBD_STATUS 0x64

/* set-1 make codes -> US layout, unshifted */
static const char sc_un[128] = {
    0,   27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' ',
};
/* shifted */
static const char sc_sh[128] = {
    0,   27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' ',
};

static int shift_down;
static int ctrl_down;
static int caps_lock;
static int e0_prefix;

void kbd_init(void)
{
    /* drain any pending byte from the controller */
    while (inb(KBD_STATUS) & 1) (void)inb(KBD_DATA);
    shift_down = 0;
    ctrl_down = 0;
    caps_lock = 0;
    e0_prefix = 0;
}

/* Caps Lock applies to letters; Shift cancels it, as on a normal keyboard. */
static char translate(uint8_t sc)
{
    char c = shift_down ? sc_sh[sc] : sc_un[sc];
    if (caps_lock) {
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        else if (shift_down && c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    }
    return c;
}

static int ctrl_code(char c)
{
    if (c >= 'a' && c <= 'z') return c - 'a' + 1;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 1;
    return 0;
}

/*
 * Process one scancode. Returns the key to report, 0 when this scancode only
 * updated modifier state, or KBD_POLL_EMPTY semantics are handled by the
 * caller (this helper never blocks). Returns -1 when the scancode produced no
 * key but the loop should keep draining.
 */
#define SCAN_AGAIN (-1)

static int scan_one(void)
{
    if (!(inb(KBD_STATUS) & 1))
        return SCAN_AGAIN;

    uint8_t sc = inb(KBD_DATA);

    if (sc == 0xe0) { e0_prefix = 1; return SCAN_AGAIN; }

    if (sc & 0x80) {
        uint8_t brk = sc & 0x7f;
        if (brk == 0x1d) ctrl_down = 0;
        if (brk == 0x2a || brk == 0x36) shift_down = 0;
        e0_prefix = 0;
        return SCAN_AGAIN;
    }

    if (e0_prefix) {
        e0_prefix = 0;
        switch (sc) {
        case 0x1d: ctrl_down = 1; return SCAN_AGAIN; /* right Ctrl */
        case 0x48: return KBD_KEY_UP;
        case 0x50: return KBD_KEY_DOWN;
        case 0x4b: return KBD_KEY_LEFT;
        case 0x4d: return KBD_KEY_RIGHT;
        case 0x47: return KBD_KEY_HOME;
        case 0x4f: return KBD_KEY_END;
        case 0x53: return KBD_KEY_DEL;
        case 0x1c: return '\n'; /* keypad Enter */
        case 0x35: return '/';
        default: return SCAN_AGAIN;        /* keypad/nav keys we ignore */
        }
    }

    if (sc == 0x1d) { ctrl_down = 1; return SCAN_AGAIN; }
    if (sc == 0x2a || sc == 0x36) { shift_down = 1; return SCAN_AGAIN; }
    if (sc == 0x3a) { caps_lock = !caps_lock; return SCAN_AGAIN; }
    /* PgUp/PgDn arrive as E0-prefixed scancodes */
    if (sc == 0x49) return KBD_KEY_PGUP;
    if (sc == 0x51) return KBD_KEY_PGDN;
    if (sc == 0x44) return KBD_KEY_F10; /* F10: leave the TUI */
    if (sc == 0x3C) return KBD_KEY_F2;  /* F2: toggle language */
    /* F1, F3..F7 select a TUI app. F2 is taken by the language toggle and
     * F10 leaves the TUI, so the app keys are the remaining ones. */
    if (sc == 0x3B) return KBD_KEY_F1;
    if (sc == 0x3D) return KBD_KEY_F3;
    if (sc == 0x3E) return KBD_KEY_F4;
    if (sc == 0x3F) return KBD_KEY_F5;
    if (sc == 0x40) return KBD_KEY_F6;
    if (sc == 0x41) return KBD_KEY_F7;

    if (sc >= 128) return SCAN_AGAIN;
    char c = translate(sc);
    if (ctrl_down) {
        if (sc == 0x1c) return '\n'; /* Ctrl+Enter */
        if (sc == 0x1a) return 27;   /* Ctrl+[ = Esc */
        int code = ctrl_code(c);
        if (code != 0) return code;
        return SCAN_AGAIN;            /* other Ctrl chords: ignore */
    }
    if (c != 0) return c;
    return SCAN_AGAIN;
}

int kbd_poll(void)
{
    for (;;) {
        int k = scan_one();
        if (k != SCAN_AGAIN)
            return k;
        if (!(inb(KBD_STATUS) & 1))
            return 0; /* nothing pending: non-blocking empty result */
    }
}

int kbd_getchar(void)
{
    for (;;) {
        int k = kbd_poll();
        if (k != 0)
            return k;
        /* no interrupts are enabled - spin briefly instead of hlt */
        __asm__ volatile("pause");
    }
}
