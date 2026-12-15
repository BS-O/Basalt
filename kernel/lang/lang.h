/* Basalt - global UI language state (M5.3).
 *
 * One process-wide setting shared by the shell and the TUI, so `lang` in bsh
 * changes what the full-screen UI shows next time it opens, and F2 inside the
 * TUI changes what the shell will use afterwards.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Identifiers are IETF-style language tags. Matching is case-insensitive. */
#define LANG_ZH_CN "zh-CN"
#define LANG_EN_US "en-US"
#define LANG_COUNT 2

/* Current tag, never NULL. Defaults to zh-CN. */
const char *lang_current(void);

/* Switch to `tag` (case-insensitive). Returns 0 on success, -1 if the tag is
 * not offered. */
int lang_set(const char *tag);

/* Index into the offered-language table: 0 = Chinese, 1 = English. */
int lang_index(void);

/* True when the current language is Chinese (used to pick label tables). */
int lang_is_zh(void);

/* i-th offered tag, or NULL past the end. */
const char *lang_available(int i);

/* Copy of the offered tags, for the `lang` command's listing. */
int lang_available_count(void);

#ifdef __cplusplus
}
#endif
