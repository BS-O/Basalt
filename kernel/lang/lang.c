/*
 * Basalt - global UI language state (M5.3).
 *
 * Deliberately tiny: a single index into a static table. No allocation, no
 * locale machinery - the kernel only needs to know which label table to draw.
 */
#include "lang.h"
#include <stddef.h>

static const char *const tags[LANG_COUNT] = {
    LANG_ZH_CN,
    LANG_EN_US,
};

/* 0 = Chinese, 1 = English. Chinese is the default. */
static int current = 0;

/* ASCII letters lowered, for case-insensitive comparison. */
static char lower(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c - 'A' + 'a');
    return c;
}

/* Case-insensitive equality that also accepts the bare language part:
 * "zh" matches "zh-CN", "en" matches "en-US". Users type the short form. */
static int tag_matches(const char *want, const char *have)
{
    const char *a = want;
    const char *b = have;
    while (*a && *b) {
        if (lower(*a) != lower(*b))
            return 0;
        a++;
        b++;
    }
    /* exact end */
    if (*a == 0 && *b == 0)
        return 1;
    /* `want` ended at the region separator: accept it */
    if (*a == 0 && *b == '-')
        return 1;
    /* `want` used an underscore instead of a dash */
    if (*a == '_' && *b == '-')
        return tag_matches(a + 1, b + 1);
    return 0;
}

const char *lang_current(void) { return tags[current]; }
int lang_index(void) { return current; }
int lang_is_zh(void) { return current == 0; }
int lang_available_count(void) { return LANG_COUNT; }

const char *lang_available(int i)
{
    if (i < 0 || i >= LANG_COUNT)
        return 0;
    return tags[i];
}

int lang_set(const char *tag)
{
    if (tag == 0)
        return -1;
    for (int i = 0; i < LANG_COUNT; i++) {
        if (tag_matches(tag, tags[i])) {
            current = i;
            return 0;
        }
    }
    return -1;
}
