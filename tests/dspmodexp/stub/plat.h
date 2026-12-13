/* tests/dspmodexp's plat.h: the clock and the turn dsprsa.c names */
#ifndef PLAT_H
#define PLAT_H
#include <stddef.h>
unsigned long pf_ms(void);
extern void (*pf_idle)(void);
#endif
