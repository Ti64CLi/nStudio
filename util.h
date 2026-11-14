/*
 * util.h
 * Minimal string helpers required by the vendored optab.c
 * (subset of nasm's util.h, same author/license).
 */
#ifndef UTIL_H_INCLUDED
#define UTIL_H_INCLUDED

#include <stddef.h>

void strupper(const char *src, char *dst, size_t maxlen);
int my_isalnum(char c);

/* Case-insensitive compare of at most n chars (stops at NUL in either).
   A generic string primitive shared by syntax.c, asmdb.c and editor.c;
   kept here so no module has to depend on syntax.h just for it. */
int strncaseeq(const char *a, const char *b, int n);

/*
 * Where a text too wide for its space has got to after `tick` steps of
 * scrolling back and forth: it rests at its start for `pause` ticks, moves a
 * pixel a tick until its end shows, rests there as long, and comes back the
 * same way, over and over.  `overflow` is how many pixels of the text do not
 * fit.  Returns how far to shift it, from 0 (its start) to `overflow` (its
 * end); always 0 for a text that fits.
 */
int scroll_bounce(int overflow, int pause, unsigned tick);

#endif /* UTIL_H_INCLUDED */
