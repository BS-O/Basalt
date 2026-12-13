/* Basalt - full-screen text UI (M5).
 *
 * A real TUI: it owns the whole framebuffer, keeps a shadow buffer of every
 * character cell, diffs against it each frame and repaints only the cells
 * that changed, then pumps keyboard events in a non-blocking loop.
 *
 * Layout:
 *   +----------------------------------------------------+
 *   | BasaltCore v0.5.0        M5        uptime 00:00:12 |  status bar (rev)
 *   +-------------------------+--------------------------+
 *   | Memory                  | Plugins                  |
 *   |  total  252 MiB         |  hello  0.2.0  [ok]      |
 *   |  used   [###-----]  12% |                          |
 *   |  free   221 MiB         |                          |
 *   +-------------------------+--------------------------+
 *   | command line (Tab focus switch, F-keys = actions)  |
 *   +----------------------------------------------------+
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Run the TUI until the user leaves it (Esc / F10 / `exit`).
 * Returns 0 when the shell should resume normally. */
int tui_run(void);

#ifdef __cplusplus
}
#endif
