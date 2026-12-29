/* memcpy en memset voor alle builds.
 * PC (simulator, tests, browser): de gewone <string.h>.
 * FM-1: freestanding, er bestaat geen <string.h>; de functies komen uit felucca-bsp chip/libc.c
 * (fm1-base linkt die mee). De declaraties moeten exact gelijk zijn aan die daar: lengte = unsigned. */
#pragma once
#if defined(__has_include)
#if __has_include(<string.h>)
#include <string.h>
#define CZ_HAVE_STRING_H 1
#endif
#endif
#ifndef CZ_HAVE_STRING_H
void *memset(void *d, int c, unsigned n);
void *memcpy(void *d, const void *s, unsigned n);
#endif
