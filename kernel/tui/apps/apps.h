/* Basalt - TUI app registry (M5.3). */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct tui_app;

/* Each app exports one accessor; the shell builds its tab list from these. */
const struct tui_app *app_top(void);
const struct tui_app *app_fm(void);
const struct tui_app *app_view(void);
const struct tui_app *app_calc(void);
const struct tui_app *app_settings(void);

void view_open(int idx);

#ifdef __cplusplus
}
#endif
