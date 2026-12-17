/*
 * Basalt - TUI app: calc (M5.3).
 *
 * A four-function calculator with a visible keypad. Keys: 0-9, + - * /,
 * Enter (=), c (clear), Backspace (delete), and '.' for decimals. Everything
 * is integer arithmetic on a fixed-point value scaled by 1000, which is
 * enough for a toy calculator and avoids pulling in floating point (the kernel
 * is built with -mgeneral-regs-only).
 */
#include "tui/app.h"
#include "tui/cjk.h"
#include "lang/lang.h"
#include <stdint.h>

#define SCALE 1000

static long acc;            /* accumulated value, scaled */
static long cur;            /* current entry, scaled */
static int cur_digits;      /* digits typed after the decimal point, -1 = none */
static char op;             /* pending operator, 0 = none */
static int fresh;           /* next digit starts a new entry */
static int error_state;

static const char *T(int zh, int en)
{
    static const char *const zh_s[] = { " 计算器 ", "错误", "按 c 清除", "按键" };
    static const char *const en_s[] = { " calc ", "error", "press c to clear", "keys" };
    return lang_is_zh() ? zh_s[zh] : en_s[en];
}

static void reset_all(void)
{
    acc = 0;
    cur = 0;
    cur_digits = -1;
    op = 0;
    fresh = 1;
    error_state = 0;
}

/* Largest value the scaled arithmetic can hold without overflowing a long.
 * `long` is 64-bit here, and products are divided by SCALE, so the useful
 * bound is sqrt(LONG_MAX * SCALE) - checked explicitly rather than trusted. */
#define CALC_MAX  (0x7fffffffffffffffL / SCALE)

static long mul_checked(long a, long b, int *overflow)
{
    /* Bound the operands before multiplying: doing the multiply first would
     * already be undefined behaviour when it overflows. */
    if (a == 0 || b == 0)
        return 0;
    long max = 0x7fffffffffffffffL;
    if (a > max / (b < 0 ? -b : b) || a < -(max / (b < 0 ? -b : b))) {
        *overflow = 1;
        return 0;
    }
    return a * b;
}

static void apply_op(void)
{
    if (op == 0) {
        acc = cur;
        return;
    }
    switch (op) {
    case '+':
        /* signed overflow is undefined behaviour, so test before adding */
        if ((cur > 0 && acc > CALC_MAX - cur) ||
            (cur < 0 && acc < -CALC_MAX - cur)) { error_state = 1; return; }
        acc += cur;
        break;
    case '-':
        if ((cur < 0 && acc > CALC_MAX + cur) ||
            (cur > 0 && acc < -CALC_MAX + cur)) { error_state = 1; return; }
        acc -= cur;
        break;
    case '*': {
        int ovf = 0;
        long p = mul_checked(acc, cur, &ovf);
        if (ovf || p / SCALE > CALC_MAX || p / SCALE < -CALC_MAX) {
            error_state = 1;
            return;
        }
        acc = p / SCALE;
        break;
    }
    case '/':
        if (cur == 0) { error_state = 1; return; }
        {
            int ovf = 0;
            long n = mul_checked(acc, SCALE, &ovf);
            if (ovf) { error_state = 1; return; }
            acc = n / cur;
        }
        break;
    default: break;
    }
    cur = acc;
}

/* Print a scaled value as "-12.345" without libc. */
static void fmt(char *out, long v)
{
    int p = 0;
    if (v < 0) { out[p++] = '-'; v = -v; }
    long whole = v / SCALE;
    long frac = v % SCALE;

    char t[24];
    int n = 0;
    if (whole == 0) t[n++] = '0';
    while (whole) { t[n++] = (char)('0' + (whole % 10)); whole /= 10; }
    while (n) out[p++] = t[--n];

    if (frac) {
        out[p++] = '.';
        char f[4];
        f[0] = (char)('0' + (frac / 100) % 10);
        f[1] = (char)('0' + (frac / 10) % 10);
        f[2] = (char)('0' + frac % 10);
        int end = 3;
        while (end > 1 && f[end - 1] == '0') end--;
        for (int i = 0; i < end; i++) out[p++] = f[i];
    }
    out[p] = 0;
}

void calc_compose(struct tui_canvas *cv)
{
    uint64_t x = cv->x, y = cv->y, w = cv->w, h = cv->h;
    tui_box(cv, x, y, w, h, T(0, 0), TC_FRAME, TC_ACCENT, TC_PANEL);

    /* display */
    uint64_t dx = x + 3, dy = y + 2;
    tui_put(cv, dx, dy, '[', TC_DIM, TC_PANEL);
    for (uint64_t i = 1; i + 1 < (w > 8 ? w - 4 : 8); i++)
        tui_put(cv, dx + i, dy, ' ', TC_TEXT, TC_PANEL);
    tui_put(cv, dx + (w > 8 ? w - 5 : 7), dy, ']', TC_DIM, TC_PANEL);

    if (error_state) {
        tui_ctext(cv, dx + 2, dy, T(1, 1), TC_ERR, TC_PANEL);
    } else {
        char buf[32];
        fmt(buf, cur);
        tui_text(cv, dx + 2, dy, buf, TC_TEXT, TC_PANEL);
        if (op) {
            char ob[4] = { ' ', op, 0, 0 };
            tui_text(cv, dx + 2 + 18, dy, ob, TC_WARN, TC_PANEL);
        }
    }

    /* pending operator / accumulator line */
    if (op && !error_state) {
        char buf[40];
        char tmp[32];
        fmt(tmp, acc);
        int p = 0;
        while (tmp[p]) { buf[p] = tmp[p]; p++; }
        buf[p++] = ' ';
        buf[p++] = op;
        buf[p] = 0;
        tui_text(cv, dx, dy + 1, buf, TC_DIM, TC_PANEL);
    }

    /* keypad */
    static const char *const pad[4] = { "7 8 9 /", "4 5 6 *", "1 2 3 -", "0 . c +" };
    uint64_t ky = dy + 3;
    for (int r = 0; r < 4; r++) {
        uint64_t row = ky + (uint64_t)r;
        if (row >= y + h - 1)
            break;
        for (int c = 0; c < 4; c++) {
            char ch = pad[r][c * 2];
            uint32_t fg = TC_TEXT;
            if (ch == '+' || ch == '-' || ch == '*' || ch == '/') fg = TC_WARN;
            if (ch == 'c') fg = TC_ERR;
            tui_put(cv, dx + (uint64_t)c * 4, row, '[', TC_DIM, TC_PANEL);
            tui_put(cv, dx + (uint64_t)c * 4 + 1, row, ch, fg, TC_PANEL);
            tui_put(cv, dx + (uint64_t)c * 4 + 2, row, ']', TC_DIM, TC_PANEL);
        }
    }

    tui_ctext(cv, dx, y + h - 2, T(2, 2), TC_DIM, TC_PANEL);
}

int calc_key(int key)
{
    if (key == 'c' || key == 'C') { reset_all(); return 1; }

    if (error_state && key != 'c' && key != 'C')
        return 0;

    if (key >= '0' && key <= '9') {
        int d = key - '0';
        if (fresh) { cur = 0; cur_digits = -1; fresh = 0; }
        if (cur_digits < 0) {
            /* Integer part: every new digit shifts the scaled value by one
             * decimal place, so multiply by 10 (not add 1). Getting this wrong
             * made "12" parse as 12/1000 and render as "0.012". */
            cur = cur * 10 + (long)d * SCALE;
        } else if (cur_digits < 3) {
            long mult = (cur_digits == 0) ? 100 : (cur_digits == 1 ? 10 : 1);
            cur += (long)d * mult;
            cur_digits++;
        }
        return 1;
    }

    if (key == '.') {
        if (fresh) { cur = 0; fresh = 0; }
        if (cur_digits < 0)
            cur_digits = 0;
        return 1;
    }

    if (key == 8) {          /* Backspace: simplest is drop the entry */
        if (!fresh) { cur = 0; cur_digits = -1; }
        return 1;
    }

    if (key == '+' || key == '-' || key == '*' || key == '/') {
        if (op && !fresh)
            apply_op();
        else if (!op)
            acc = cur;
        op = (char)key;
        fresh = 1;
        return 1;
    }

    if (key == '\n' || key == '=') {
        apply_op();
        op = 0;
        fresh = 1;
        return 1;
    }

    return 0;
}

void calc_enter(void) { reset_all(); }

static const struct tui_app calc_app = {
    "calc", "计算器", calc_compose, calc_key, calc_enter
};
const struct tui_app *app_calc(void) { return &calc_app; }
