/* Basalt - panic entry points (M2). */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Print a message and park the CPU forever. Never returns. */
void panic(const char *msg) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
