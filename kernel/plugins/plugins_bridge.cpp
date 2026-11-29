/*
 * Basalt - plugin service table C++ bridges.
 *
 * struct bspl_api is C-ABI, but console_putc/fb_clear/halt live behind C++
 * namespaces (or inline asm). These thin wrappers are the only C++ the plugin
 * loader links against.
 */
#include "plugins.h"
#include "cpu/halt.h"
#include "console/console.h"

extern "C" void plugins_cxx_putc(char c) { basalt::console::putc(c); }
extern "C" void plugins_cxx_fb_clear(void) { basalt::console::fb_clear(); }
extern "C" void plugins_cxx_halt(void) { basalt::halt(); }
