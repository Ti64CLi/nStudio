/*
 * util.c
 * Minimal string helpers required by the vendored optab.c
 * (subset of nasm's util.c, same author/license).
 */

#include <ctype.h>

#include "util.h"

void strupper(const char *src, char *dst, size_t maxlen) {
  size_t i;
  for (i = 0; i < maxlen - 1 && src[i]; i++)
    dst[i] = (char)toupper((unsigned char)src[i]);

  dst[i] = '\0';
}

int my_isalnum(char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z');
}

int scroll_bounce(int overflow, int pause, unsigned tick) {
  if (overflow <= 0)
    return 0;
  if (pause < 0)
    pause = 0;

  unsigned run = (unsigned)overflow, rest = (unsigned)pause;
  unsigned t = tick % (2 * (rest + run));

  if (t < rest)
    return 0; /* resting at the start */
  t -= rest;
  if (t < run)
    return (int)t; /* towards the end */
  t -= run;
  if (t < rest)
    return overflow; /* resting at the end */
  t -= rest;
  return overflow - (int)t; /* back towards the start */
}

/* Case-insensitive compare of at most n chars */
int strncaseeq(const char *a, const char *b, int n) {
  int i;
  for (i = 0; i < n; i++) {
    if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
      return 0;
    if (!a[i])
      return 1;
  }
  return 1;
}
