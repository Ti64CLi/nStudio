/*
 * gfx.c
 * Shared graphics implementation for TI-Nspire CX / CX II (Ndless)
 */

#include <keys.h>
#include <libndls.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

/* --------------------------------------------------------------*/
/* Framebuffer & Lifecycle                                      */
/* --------------------------------------------------------------*/

static uint16_t fb[GFX_W * GFX_H];
uint16_t *gfx_framebuffer(void) { return fb; }

static int gfx_initialised = 0;
static int clip_x0 = 0, clip_y0 = 0, clip_x1 = GFX_W, clip_y1 = GFX_H;

void gfx_set_clip(int x, int y, int w, int h) {
  clip_x0 = x < 0 ? 0 : x;
  clip_y0 = y < 0 ? 0 : y;
  clip_x1 = x + w > GFX_W ? GFX_W : x + w;
  clip_y1 = y + h > GFX_H ? GFX_H : y + h;
}

void gfx_clear_clip(void) {
  clip_x0 = 0;
  clip_y0 = 0;
  clip_x1 = GFX_W;
  clip_y1 = GFX_H;
}

void gfx_init(void) {
  if (!gfx_initialised) {
    lcd_init(SCR_320x240_565);
    gfx_clear_clip();
    gfx_initialised = 1;
  }
}
void gfx_deinit(void) {
  if (gfx_initialised) {
    lcd_init(SCR_TYPE_INVALID);
    gfx_initialised = 0;
  }
}
/* Unconditionally reclaim the LCD after a child program (e.g. a build tool
   run by nl_exec) may have changed the screen mode.  Unlike gfx_init, this
   ignores the initialised flag. */
void gfx_reinit(void) {
  lcd_init(SCR_320x240_565);
  gfx_clear_clip();
  gfx_initialised = 1;
}
void gfx_flip(void) { lcd_blit(fb, SCR_320x240_565); }

/* --------------------------------------------------------------*/
/* Primitives (Clip-Aware)                                      */
/* --------------------------------------------------------------*/

#ifdef GFX_HOST_TEXT
/* The editor test harness (tests/editor_host.c) is told what text is drawn
   where, and which areas are painted over, so it can read the screen back as
   text.  Never part of the calculator build. */
void gfx_host_text(int x, int y, char ch);
void gfx_host_clear(int x, int y, int w, int h);
#endif

void gfx_setpixel(int x, int y, uint16_t col) {
  if (x >= clip_x0 && x < clip_x1 && y >= clip_y0 && y < clip_y1)
    fb[y * GFX_W + x] = col;
}

void gfx_fillrect(int x, int y, int w, int h, uint16_t col) {
  int cx0 = x < clip_x0 ? clip_x0 : x;
  int cy0 = y < clip_y0 ? clip_y0 : y;
  int cx1 = x + w > clip_x1 ? clip_x1 : x + w;
  int cy1 = y + h > clip_y1 ? clip_y1 : y + h;

  int run = cx1 - cx0;
  if (run <= 0)
    return;
#ifdef GFX_HOST_TEXT
  if (cy1 > cy0)
    gfx_host_clear(cx0, cy0, run, cy1 - cy0);
#endif

  for (int r = cy0; r < cy1; r++) {
    uint16_t *row = fb + r * GFX_W + cx0;

    for (int c = 0; c < run; c++)
      row[c] = col;
  }
}

void gfx_hline(int x, int y, int len, uint16_t col) {
  if (y < clip_y0 || y >= clip_y1)
    return;
  int cx0 = x < clip_x0 ? clip_x0 : x;
  int cx1 = x + len > clip_x1 ? clip_x1 : x + len;

  int run = cx1 - cx0;
  if (run <= 0)
    return;

  uint16_t *row = fb + y * GFX_W + cx0;

  for (int c = 0; c < run; c++)
    row[c] = col;
}

void gfx_vline(int x, int y, int len, uint16_t col) {
  if (x < clip_x0 || x >= clip_x1)
    return;
  int cy0 = y < clip_y0 ? clip_y0 : y;
  int cy1 = y + len > clip_y1 ? clip_y1 : y + len;

  int run = cy1 - cy0;
  if (run <= 0)
    return;

  uint16_t *column = fb + cy0 * GFX_W + x;

  for (int r = 0; r < run; r++) {
    *column = col;
    column += GFX_W;
  }
}

void gfx_borderrect(int x, int y, int w, int h, uint16_t fill,
                    uint16_t border) {
  gfx_fillrect(x, y, w, h, fill);
  gfx_hline(x, y, w, border);
  gfx_hline(x, y + h - 1, w, border);
  gfx_vline(x, y, h, border);
  gfx_vline(x + w - 1, y, h, border);
}

/* --------------------------------------------------------------*/
/* 5x8 bitmap font (ASCII 32-126)                               */
/* --------------------------------------------------------------*/

static const uint8_t font5x8[][GFX_FONT_H] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' 32 */
    {0x04, 0x04, 0x04, 0x04, 0x00, 0x04, 0x00, 0x00}, /* '!' 33 */
    {0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /* '"' 34 */
    {0x0A, 0x1F, 0x0A, 0x0A, 0x1F, 0x0A, 0x00, 0x00}, /* '#' 35 */
    {0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04, 0x00}, /* '$' 36 */
    {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03, 0x00}, /* '%' 37 */
    {0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D, 0x00}, /* '&' 38 */
    {0x0C, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00}, /* ''' 39 */
    {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02, 0x00}, /* '(' 40 */
    {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08, 0x00}, /* ')' 41 */
    {0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00, 0x00}, /* '*' 42 */
    {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00, 0x00}, /* '+' 43 */
    {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08, 0x00}, /* ',' 44 */
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00}, /* '-' 45 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x00}, /* '.' 46 */
    {0x01, 0x02, 0x02, 0x04, 0x08, 0x10, 0x10, 0x00}, /* '/' 47 */
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E, 0x00}, /* '0' 48 */
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00}, /* '1' 49 */
    {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F, 0x00}, /* '2' 50 */
    {0x1F, 0x02, 0x04, 0x06, 0x01, 0x11, 0x0E, 0x00}, /* '3' 51 */
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02, 0x00}, /* '4' 52 */
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E, 0x00}, /* '5' 53 */
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E, 0x00}, /* '6' 54 */
    {0x1F, 0x01, 0x02, 0x04, 0x04, 0x04, 0x04, 0x00}, /* '7' 55 */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E, 0x00}, /* '8' 56 */
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C, 0x00}, /* '9' 57 */
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00, 0x00}, /* ':' 58 */
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x04, 0x08, 0x00}, /* ';' 59 */
    {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02, 0x00}, /* '<' 60 */
    {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00, 0x00}, /* '=' 61 */
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08, 0x00}, /* '>' 62 */
    {0x0E, 0x11, 0x02, 0x04, 0x04, 0x00, 0x04, 0x00}, /* '?' 63 */
    {0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E, 0x00}, /* '@' 64 */
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x00}, /* 'A' 65 */
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E, 0x00}, /* 'B' 66 */
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E, 0x00}, /* 'C' 67 */
    {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C, 0x00}, /* 'D' 68 */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F, 0x00}, /* 'E' 69 */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10, 0x00}, /* 'F' 70 */
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F, 0x00}, /* 'G' 71 */
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x00}, /* 'H' 72 */
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00}, /* 'I' 73 */
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C, 0x00}, /* 'J' 74 */
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11, 0x00}, /* 'K' 75 */
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F, 0x00}, /* 'L' 76 */
    {0x11, 0x1B, 0x15, 0x11, 0x11, 0x11, 0x11, 0x00}, /* 'M' 77 */
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11, 0x00}, /* 'N' 78 */
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00}, /* 'O' 79 */
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10, 0x00}, /* 'P' 80 */
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D, 0x00}, /* 'Q' 81 */
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11, 0x00}, /* 'R' 82 */
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E, 0x00}, /* 'S' 83 */
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00}, /* 'T' 84 */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00}, /* 'U' 85 */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04, 0x00}, /* 'V' 86 */
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11, 0x00}, /* 'W' 87 */
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11, 0x00}, /* 'X' 88 */
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x00}, /* 'Y' 89 */
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F, 0x00}, /* 'Z' 90 */
    {0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E, 0x00}, /* '[' 91 */
    {0x10, 0x08, 0x08, 0x04, 0x02, 0x02, 0x01, 0x00}, /* '\' 92 */
    {0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E, 0x00}, /* ']' 93 */
    {0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00}, /* '^' 94 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00}, /* '_' 95 */
    {0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00}, /* '`' 96 */
    {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F, 0x00}, /* 'a' 97 */
    {0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E, 0x00}, /* 'b' 98 */
    {0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E, 0x00}, /* 'c' 99 */
    {0x01, 0x01, 0x0F, 0x11, 0x11, 0x11, 0x0F, 0x00}, /* 'd' 100 */
    {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E, 0x00}, /* 'e' 101 */
    {0x06, 0x08, 0x08, 0x1C, 0x08, 0x08, 0x08, 0x00}, /* 'f' 102 */
    {0x00, 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E}, /* 'g' 103 */
    {0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x00}, /* 'h' 104 */
    {0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E, 0x00}, /* 'i' 105 */
    {0x02, 0x00, 0x06, 0x02, 0x02, 0x02, 0x12, 0x0C}, /* 'j' 106 */
    {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12, 0x00}, /* 'k' 107 */
    {0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00}, /* 'l' 108 */
    {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11, 0x00}, /* 'm' 109 */
    {0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x00}, /* 'n' 110 */
    {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E, 0x00}, /* 'o' 111 */
    {0x00, 0x00, 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10}, /* 'p' 112 */
    {0x00, 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x01}, /* 'q' 113 */
    {0x00, 0x00, 0x16, 0x18, 0x10, 0x10, 0x10, 0x00}, /* 'r' 114 */
    {0x00, 0x00, 0x0E, 0x10, 0x0E, 0x01, 0x1E, 0x00}, /* 's' 115 */
    {0x08, 0x08, 0x1C, 0x08, 0x08, 0x08, 0x06, 0x00}, /* 't' 116 */
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x0F, 0x00}, /* 'u' 117 */
    {0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04, 0x00}, /* 'v' 118 */
    {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A, 0x00}, /* 'w' 119 */
    {0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x00}, /* 'x' 120 */
    {0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E, 0x00}, /* 'y' 121 */
    {0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F, 0x00}, /* 'z' 122 */
    {0x06, 0x04, 0x04, 0x08, 0x04, 0x04, 0x06, 0x00}, /* '{' 123 */
    {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00}, /* '|' 124 */
    {0x0C, 0x04, 0x04, 0x02, 0x04, 0x04, 0x0C, 0x00}, /* '}' 125 */
    {0x00, 0x08, 0x15, 0x02, 0x00, 0x00, 0x00, 0x00}, /* '~' 126 */
};

int gfx_drawchar(int x, int y, char ch, uint16_t fg, uint16_t bg) {
#ifdef GFX_HOST_TEXT
  if (x >= clip_x0 && x + GFX_CHAR_W <= clip_x1 && y >= clip_y0 &&
      y + GFX_FONT_H <= clip_y1)
    gfx_host_text(x, y, ch);
#endif
  uint8_t idx = (uint8_t)ch;
  if (idx < 32 || idx > 126)
    idx = 63;
  const uint8_t *glyph = font5x8[idx - 32];

  /* Quick out-of-clip check for the whole cell */
  if (x + GFX_CHAR_W <= clip_x0 || x >= clip_x1 || y + GFX_FONT_H <= clip_y0 ||
      y >= clip_y1)
    return GFX_CHAR_W;

  for (int row = 0; row < GFX_FONT_H; row++) {
    int py = y + row;
    if (py < clip_y0 || py >= clip_y1)
      continue;
    uint8_t bits = glyph[row];
    uint16_t *rowptr = fb + py * GFX_W;
    for (int col = 0; col < GFX_FONT_W; col++) {
      int px = x + col;
      if (px >= clip_x0 && px < clip_x1)
        rowptr[px] = (bits & (0x10 >> col)) ? fg : bg;
    }
    /* Trailing gap pixel */
    int px = x + GFX_FONT_W;
    if (px >= clip_x0 && px < clip_x1)
      rowptr[px] = bg;
  }
  return GFX_CHAR_W;
}

int gfx_drawstr(int x, int y, const char *s, uint16_t fg, uint16_t bg) {
  while (*s)
    x += gfx_drawchar(x, y, *s++, fg, bg);
  return x;
}

void gfx_drawstr_clipped(int x, int y, const char *s, uint16_t fg, uint16_t bg,
                         int maxw) {
  int cx = x;
  while (*s && cx + GFX_CHAR_W <= x + maxw) {
    cx += gfx_drawchar(cx, y, *s++, fg, bg);
  }
  if (cx < x + maxw)
    gfx_fillrect(cx, y, x + maxw - cx, GFX_FONT_H, bg);
}

/* --------------------------------------------------------------*/
/*  Modal alert window                                           */
/* --------------------------------------------------------------*/

#define WIN_MIN_W 160
#define WIN_MAX_W 300
#define WIN_MIN_H 60
#define WIN_MAX_H 200
#define WIN_TITLE_H 13
#define WIN_BODY_PAD 6
#define WIN_BTN_H 14
#define WIN_BORDER 1
#define WIN_H_PAD 8 /* horizontal padding inside body */

void gfx_window_alert(const char *title, const char **lines, int nlines,
                      const char *ok_label) {
  if (!ok_label)
    ok_label = "OK";

  int title_chars = title ? (int)strlen(title) : 0;
  int max_body_chars = 0;
  int i;

  for (i = 0; i < nlines; i++) {
    int l = lines[i] ? (int)strlen(lines[i]) : 0;
    if (l > max_body_chars)
      max_body_chars = l;
  }
  int ok_chars = (int)strlen(ok_label);

  int content_w = max_body_chars * GFX_CHAR_W;
  if (title_chars * GFX_CHAR_W > content_w)
    content_w = title_chars * GFX_CHAR_W;
  if (ok_chars * GFX_CHAR_W + 8 > content_w)
    content_w = ok_chars * GFX_CHAR_W + 8;

  int win_w = content_w + WIN_H_PAD * 2 + WIN_BORDER * 2;
  if (win_w < WIN_MIN_W)
    win_w = WIN_MIN_W;
  if (win_w > WIN_MAX_W)
    win_w = WIN_MAX_W;

  int body_h = nlines * (GFX_FONT_H + 2);
  int win_h = WIN_TITLE_H + WIN_BODY_PAD + body_h + WIN_BODY_PAD + WIN_BTN_H +
              WIN_BORDER;

  int wx = (GFX_W - win_w) / 2;
  int wy = (GFX_H - win_h) / 2;

  gfx_fillrect(wx + 3, wy + 3, win_w, win_h, g_default_theme.border_dark);

  gfx_borderrect(wx, wy, win_w, win_h, g_default_theme.border_light,
                 g_default_theme.border_dark);

  gfx_fillrect(wx + WIN_BORDER, wy + WIN_BORDER, win_w - WIN_BORDER * 2,
               WIN_TITLE_H, g_default_theme.title_bg);
  if (title) {
    gfx_drawstr_clipped(
        wx + WIN_H_PAD, wy + WIN_BORDER + (WIN_TITLE_H - GFX_FONT_H) / 2, title,
        g_default_theme.title_fg, g_default_theme.title_bg,
        win_w - WIN_H_PAD * 2);
  }

  int body_top = wy + WIN_BORDER + WIN_TITLE_H;
  int body_area_h = win_h - WIN_BORDER - WIN_TITLE_H - WIN_BTN_H - WIN_BORDER;
  gfx_fillrect(wx + WIN_BORDER, body_top, win_w - WIN_BORDER * 2, body_area_h,
               g_default_theme.bg);

  int inner_w = win_w - WIN_BORDER * 2 - WIN_H_PAD * 2;
  for (i = 0; i < nlines; i++) {
    if (!lines[i])
      continue;
    int ty = body_top + WIN_BODY_PAD + i * (GFX_FONT_H + 2);
    gfx_drawstr_clipped(wx + WIN_BORDER + WIN_H_PAD, ty, lines[i],
                        g_default_theme.fg, g_default_theme.bg, inner_w);
  }

  int sep_y = wy + win_h - WIN_BTN_H - WIN_BORDER;
  gfx_hline(wx + WIN_BORDER, sep_y, win_w - WIN_BORDER * 2,
            g_default_theme.border_light);

  gfx_fillrect(wx + WIN_BORDER, sep_y + 1, win_w - WIN_BORDER * 2,
               WIN_BTN_H - 1, g_default_theme.bg);

  int btn_label_w = (int)strlen(ok_label) * GFX_CHAR_W;
  int btn_w = btn_label_w + 8;
  int btn_h = GFX_FONT_H + 4;
  int btn_x = wx + (win_w - btn_w) / 2;
  int btn_y = sep_y + (WIN_BTN_H - btn_h) / 2;

  gfx_borderrect(btn_x, btn_y, btn_w, btn_h, g_default_theme.accent,
                 g_default_theme.border_light);
  gfx_drawstr(btn_x + 4, btn_y + 2, ok_label, g_default_theme.accent_text,
              g_default_theme.accent);

  gfx_flip();

  while (any_key_pressed()) {
    msleep(20);
  }

  for (;;) {
    if (isKeyPressed(KEY_NSPIRE_ENTER) || isKeyPressed(KEY_NSPIRE_SPACE) ||
        isKeyPressed(KEY_NSPIRE_ESC) || isKeyPressed(KEY_NSPIRE_CLICK)) {
      while (any_key_pressed()) {
        msleep(20);
      }
      return;
    }

    msleep(20);
    idle();
  }
}

/* ================================================================
 * gfx_menu  -  full-screen vertical selection menu
 * ================================================================ */

#define MENU_HEADER_H 52   /* px: logo/title area at top             */
#define MENU_ITEM_H 22     /* px: height of each menu row            */
#define MENU_ITEM_PAD_X 16 /* px: left indent of item text           */
#define MENU_FOOTER_H 12   /* px: hint bar at bottom                 */

static void menu_draw_item(int idx, int sel, const char *label) {
  int y = MENU_HEADER_H + idx * MENU_ITEM_H;
  int is_sel = (idx == sel);

  uint16_t bg = is_sel ? g_default_theme.accent : g_default_theme.bg;
  uint16_t fg = is_sel ? g_default_theme.accent_text : g_default_theme.fg;

  gfx_fillrect(0, y, GFX_W, MENU_ITEM_H, bg);

  if (is_sel)
    gfx_fillrect(0, y, 3, MENU_ITEM_H, g_default_theme.border_light);

  int ty = y + (MENU_ITEM_H - GFX_FONT_H) / 2;
  gfx_drawstr(MENU_ITEM_PAD_X, ty, label, fg, bg);

  gfx_hline(MENU_ITEM_PAD_X, y + MENU_ITEM_H - 1, GFX_W - MENU_ITEM_PAD_X,
            g_default_theme.item_bg);
}

static void menu_render(const char *title, const char *subtitle,
                        const char **items, int nitems, int sel) {
  int i;

  gfx_fillrect(0, 0, GFX_W, GFX_H, g_default_theme.bg);

  gfx_fillrect(0, 0, GFX_W, MENU_HEADER_H, g_default_theme.title_bg);

  gfx_fillrect(0, 0, 4, MENU_HEADER_H, g_default_theme.accent);

  int title_y = (subtitle ? 10 : 20);
  gfx_drawstr(12, title_y, title, g_default_theme.title_fg,
              g_default_theme.title_bg);
  gfx_drawstr(12, title_y + 1, title, g_default_theme.title_fg,
              g_default_theme.title_bg);

  if (subtitle) {
    gfx_drawstr(13, title_y + GFX_FONT_H + 6, subtitle,
                g_default_theme.border_light, g_default_theme.title_bg);
  }

  for (i = 0; i < nitems; i++)
    menu_draw_item(i, sel, items[i]);

  int list_bottom = MENU_HEADER_H + nitems * MENU_ITEM_H;
  if (list_bottom < GFX_H - MENU_FOOTER_H)
    gfx_fillrect(0, list_bottom, GFX_W, GFX_H - MENU_FOOTER_H - list_bottom,
                 g_default_theme.bg);

  int fy = GFX_H - MENU_FOOTER_H;
  gfx_fillrect(0, fy, GFX_W, MENU_FOOTER_H, g_default_theme.title_bg);
  gfx_drawstr_clipped(
      4, fy + 2, "Up/Down: navigate    Enter: select    Esc: quit",
      g_default_theme.border_light, g_default_theme.title_bg, GFX_W - 8);

  gfx_flip();
}

int gfx_menu(const char *title, const char *subtitle, const char **items,
             int nitems, int initial_sel) {
  int sel = initial_sel;
  if (sel < 0)
    sel = 0;
  if (sel >= nitems)
    sel = nitems - 1;

  while (any_key_pressed())
    msleep(20);
  menu_render(title, subtitle, items, nitems, sel);

  for (;;) {
    NavAction nav = gfx_poll_nav();
    if (nav == NAV_NONE) {
      msleep(16);
      idle();
      continue;
    }

    if (nav == NAV_UP) {
      if (sel > 0) {
        sel--;
        menu_render(title, subtitle, items, nitems, sel);
      }
    } else if (nav == NAV_DOWN) {
      if (sel < nitems - 1) {
        sel++;
        menu_render(title, subtitle, items, nitems, sel);
      }
    } else if (nav == NAV_ENTER) {
      while (any_key_pressed())
        msleep(20);
      return sel;
    } else if (nav == NAV_ESC) {
      while (any_key_pressed())
        msleep(20);
      return -1;
    }
  }
}

/* ================================================================
 * Shared character keymap (editor + text-input dialogs)
 *
 * CX/CX II are touchpad-only, so keys whose touchpad position is a
 * dummy (KEY_NSPIRE_QUES / GTHAN / LTHAN) are omitted - they can never
 * be detected on this hardware.  The physical "?!" key on the CX is
 * KEY_NSPIRE_QUESEXCL.
 * ================================================================ */
const GfxKeyMap gfx_char_keymap[] = {
    {KEY_NSPIRE_A, 'a', 'A', 0},           {KEY_NSPIRE_B, 'b', 'B', 0},
    {KEY_NSPIRE_C, 'c', 'C', 0},           {KEY_NSPIRE_D, 'd', 'D', 0},
    {KEY_NSPIRE_E, 'e', 'E', 0},           {KEY_NSPIRE_F, 'f', 'F', 0},
    {KEY_NSPIRE_G, 'g', 'G', 0},           {KEY_NSPIRE_H, 'h', 'H', 0},
    {KEY_NSPIRE_I, 'i', 'I', 0},           {KEY_NSPIRE_J, 'j', 'J', 0},
    {KEY_NSPIRE_K, 'k', 'K', 0},           {KEY_NSPIRE_L, 'l', 'L', 0},
    {KEY_NSPIRE_M, 'm', 'M', 0},           {KEY_NSPIRE_N, 'n', 'N', 0},
    {KEY_NSPIRE_O, 'o', 'O', 0},           {KEY_NSPIRE_P, 'p', 'P', 0},
    {KEY_NSPIRE_Q, 'q', 'Q', 0},           {KEY_NSPIRE_R, 'r', 'R', 0},
    {KEY_NSPIRE_S, 's', 'S', 0},           {KEY_NSPIRE_T, 't', 'T', 0},
    {KEY_NSPIRE_U, 'u', 'U', 0},           {KEY_NSPIRE_V, 'v', 'V', 0},
    {KEY_NSPIRE_W, 'w', 'W', 0},           {KEY_NSPIRE_X, 'x', 'X', 0},
    {KEY_NSPIRE_Y, 'y', 'Y', 0},           {KEY_NSPIRE_Z, 'z', 'Z', 0},
    {KEY_NSPIRE_0, '0', ')', 0},           {KEY_NSPIRE_1, '1', '!', 0},
    {KEY_NSPIRE_2, '2', '@', 0},           {KEY_NSPIRE_3, '3', '#', 0},
    {KEY_NSPIRE_4, '4', '$', 0},           {KEY_NSPIRE_5, '5', '%', 0},
    {KEY_NSPIRE_6, '6', '^', 0},           {KEY_NSPIRE_7, '7', '&', 0},
    {KEY_NSPIRE_8, '8', '*', 0},           {KEY_NSPIRE_9, '9', '(', 0},
    {KEY_NSPIRE_COMMA, ',', '<', 0},       {KEY_NSPIRE_PERIOD, '.', '>', 0},
    {KEY_NSPIRE_COLON, ':', ';', 0},       {KEY_NSPIRE_DIVIDE, '/', '?', 0},
    {KEY_NSPIRE_MINUS, '-', '_', 0},       {KEY_NSPIRE_PLUS, '+', '=', 0},
    {KEY_NSPIRE_LP, '(', '[', '{'},        {KEY_NSPIRE_RP, ')', ']', '}'},
    {KEY_NSPIRE_SPACE, ' ', ' ', 0},       {KEY_NSPIRE_EXP, '^', '~', 0},
    {KEY_NSPIRE_BAR, '|', '\\', 0},        {KEY_NSPIRE_QUOTE, '"', '"', 0},
    {KEY_NSPIRE_APOSTROPHE, '\'', '`', 0}, {KEY_NSPIRE_MULTIPLY, '*', '*', 0},
    {KEY_NSPIRE_EQU, '=', '+', 0},         {KEY_NSPIRE_QUESEXCL, '?', '!', 0},
};

const int gfx_char_keymap_size =
    (int)(sizeof(gfx_char_keymap) / sizeof(gfx_char_keymap[0]));

/* ================================================================
 * gfx_input_filename  -  single-line text input dialog
 * ================================================================ */

#define INP_WIN_W 260
#define INP_WIN_H 70
#define INP_TITLE_H 13
#define INP_FIELD_H 14 /* text field box height */
#define INP_PAD 8

static void input_render(const char *title, const char *prompt, const char *buf,
                         int cursor, int wx, int wy) {
  uint16_t fld_bg = g_default_theme.item_bg;
  gfx_fillrect(wx + 3, wy + 3, INP_WIN_W, INP_WIN_H, g_default_theme.border_dark);
  gfx_borderrect(wx, wy, INP_WIN_W, INP_WIN_H, g_default_theme.border_light,
                 g_default_theme.border_dark);
  gfx_fillrect(wx + 1, wy + 1, INP_WIN_W - 2, INP_TITLE_H,
               g_default_theme.title_bg);
  gfx_drawstr_clipped(wx + INP_PAD, wy + 1 + (INP_TITLE_H - GFX_FONT_H) / 2,
                      title, g_default_theme.title_fg, g_default_theme.title_bg,
                      INP_WIN_W - INP_PAD * 2);
  int body_y = wy + 1 + INP_TITLE_H;
  int body_h = INP_WIN_H - INP_TITLE_H - 2;
  gfx_fillrect(wx + 1, body_y, INP_WIN_W - 2, body_h, g_default_theme.bg);

  int prompt_y = body_y + INP_PAD / 2;
  if (prompt) {
    gfx_drawstr(wx + INP_PAD, prompt_y, prompt, g_default_theme.border_light,
                g_default_theme.bg);
    prompt_y += GFX_FONT_H + 3;
  }

  int field_x = wx + INP_PAD;
  int field_w = INP_WIN_W - INP_PAD * 2;
  int field_y = prompt_y;
  gfx_borderrect(field_x, field_y, field_w, INP_FIELD_H, fld_bg,
                 g_default_theme.border_light);

  int text_x = field_x + 2;
  int text_y = field_y + (INP_FIELD_H - GFX_FONT_H) / 2;
  int max_vis = (field_w - 4) / GFX_CHAR_W;
  int len = (int)strlen(buf);

  int start = 0;
  if (cursor >= max_vis)
    start = cursor - max_vis + 1;

  int i;
  for (i = 0; i < max_vis; i++) {
    int idx = start + i;
    int cx = text_x + i * GFX_CHAR_W;
    int is_cur = (idx == cursor);
    uint16_t cur_fg = g_default_theme.accent_text;
    uint16_t cur_bg = g_default_theme.accent;
    if (idx < len) {
      gfx_drawchar(cx, text_y, buf[idx], is_cur ? cur_fg : g_default_theme.fg,
                   is_cur ? cur_bg : fld_bg);
    } else if (is_cur) {
      gfx_drawchar(cx, text_y, ' ', cur_fg, cur_bg);
    } else {
      gfx_drawchar(cx, text_y, ' ', g_default_theme.fg, fld_bg);
    }
  }

  int hint_y = field_y + INP_FIELD_H + 3;
  gfx_drawstr_clipped(field_x, hint_y, "Enter:confirm  Esc:cancel",
                      g_default_theme.border_light, g_default_theme.bg,
                      field_w);

  gfx_flip();
}

/* Movement pseudo-actions fed through the repeat gate (distinct from
   the printable character codes and from -1 = backspace). */
#define INP_LEFT (-2)
#define INP_RIGHT (-3)
#define INP_HOME (-4)
#define INP_END (-5)

int gfx_input_filename(const char *title, const char *prompt, char *out,
                       int outmax) {

  int wx = (GFX_W - INP_WIN_W) / 2;
  int wy = (GFX_H - INP_WIN_H) / 2;

  char buf[256];
  /* Pre-seed with the caller's current value so the field is editable
     rather than always starting blank. */
  int len = (int)strlen(out);
  if (len > (int)sizeof(buf) - 1)
    len = (int)sizeof(buf) - 1;
  memcpy(buf, out, len);
  buf[len] = '\0';
  int cursor = len;

  GfxRepeat rep = {0, 0};

  while (any_key_pressed()) {
    msleep(20);
    idle();
  }

  input_render(title, prompt, buf, cursor, wx, wy);

  for (;;) {
    int ch = 0;
    int action = 0;
    int shift = (int)isKeyPressed(KEY_NSPIRE_SHIFT);

    if (isKeyPressed(KEY_NSPIRE_ENTER)) {
      while (any_key_pressed()) {
        msleep(20);
        idle();
      }
      if (len == 0)
        continue;
      int copy = len < outmax - 1 ? len : outmax - 1;
      memcpy(out, buf, copy);
      out[copy] = '\0';
      return 1;
    }
    if (isKeyPressed(KEY_NSPIRE_ESC)) {
      while (any_key_pressed()) {
        msleep(20);
        idle();
      }
      return 0;
    }

    if (isKeyPressed(KEY_NSPIRE_DEL))
      action = -1;
    else if (isKeyPressed(KEY_NSPIRE_LEFT))
      action = INP_LEFT;
    else if (isKeyPressed(KEY_NSPIRE_RIGHT))
      action = INP_RIGHT;
    else if (isKeyPressed(KEY_NSPIRE_HOME))
      action = INP_HOME;
    else if (isKeyPressed(KEY_NSPIRE_DOC))
      action = INP_END;
    else {
      for (int i = 0; i < gfx_char_keymap_size; i++) {
        if (isKeyPressed(gfx_char_keymap[i].key)) {
          ch = shift ? (unsigned char)gfx_char_keymap[i].shifted
                     : (unsigned char)gfx_char_keymap[i].normal;
          action = ch;
          break;
        }
      }
    }

    if (gfx_repeat_gate(&rep, action, 0, 0) == 0) {
      msleep(16);
      idle();
      continue;
    }

    if (action == -1) {
      if (cursor > 0) {
        memmove(buf + cursor - 1, buf + cursor, len - cursor + 1);
        cursor--;
        len--;
      }
    } else if (action == INP_LEFT) {
      if (cursor > 0)
        cursor--;
    } else if (action == INP_RIGHT) {
      if (cursor < len)
        cursor++;
    } else if (action == INP_HOME) {
      cursor = 0;
    } else if (action == INP_END) {
      cursor = len;
    } else if (ch >= 32 && ch < 128 && len < outmax - 1 && len < 254) {
      memmove(buf + cursor + 1, buf + cursor, len - cursor + 1);
      buf[cursor] = (char)ch;
      cursor++;
      len++;
    }

    input_render(title, prompt, buf, cursor, wx, wy);

    msleep(16);
    idle();
  }
}

/* ================================================================
 * Confirm dialogs (buttons)
 *
 * Both confirm2 and confirm3 delegate to a shared backend that draws
 * the chrome and runs the input loop for an arbitrary button row.
 * ================================================================ */

static int measure_buttons_w(const char **labels, const int *widths, int n,
                             int gap) {
  int total = 0;
  for (int i = 0; i < n; i++)
    total += widths[i] + (i < n - 1 ? gap : 0);
  (void)labels;
  return total;
}

static int confirm_draw_frame(int wx, int wy, int win_w, int win_h,
                              const char *title, const char **body, int nbody) {
  gfx_fillrect(wx + 3, wy + 3, win_w, win_h, g_default_theme.border_dark);
  gfx_borderrect(wx, wy, win_w, win_h, g_default_theme.border_light,
                 g_default_theme.border_dark);

  gfx_fillrect(wx + WIN_BORDER, wy + WIN_BORDER, win_w - WIN_BORDER * 2,
               WIN_TITLE_H, g_default_theme.title_bg);
  if (title) {
    gfx_drawstr_clipped(
        wx + WIN_H_PAD, wy + WIN_BORDER + (WIN_TITLE_H - GFX_FONT_H) / 2, title,
        g_default_theme.title_fg, g_default_theme.title_bg,
        win_w - WIN_H_PAD * 2);
  }

  int body_top = wy + WIN_BORDER + WIN_TITLE_H;
  int body_area_h = win_h - WIN_BORDER - WIN_TITLE_H - WIN_BTN_H - WIN_BORDER;
  gfx_fillrect(wx + WIN_BORDER, body_top, win_w - WIN_BORDER * 2, body_area_h,
               g_default_theme.bg);

  int inner_w = win_w - WIN_BORDER * 2 - WIN_H_PAD * 2;
  for (int i = 0; i < nbody; i++) {
    if (!body[i])
      continue;
    int ty = body_top + WIN_BODY_PAD + i * (GFX_FONT_H + 2);
    gfx_drawstr_clipped(wx + WIN_BORDER + WIN_H_PAD, ty, body[i],
                        g_default_theme.fg, g_default_theme.bg, inner_w);
  }

  int sep_y = wy + win_h - WIN_BTN_H - WIN_BORDER;
  gfx_hline(wx + WIN_BORDER, sep_y, win_w - WIN_BORDER * 2,
            g_default_theme.border_light);
  gfx_fillrect(wx + WIN_BORDER, sep_y + 1, win_w - WIN_BORDER * 2,
               WIN_BTN_H - 1, g_default_theme.bg);
  return sep_y;
}

static void confirm_draw_buttons(int wx, int win_w, int sep_y,
                                 const char **btns, const int *bw, int n,
                                 int gap, int focus) {
  int btns_w = measure_buttons_w(btns, bw, n, gap);
  int start_x = wx + (win_w - btns_w) / 2;
  int btn_y = sep_y + (WIN_BTN_H - (GFX_FONT_H + 4)) / 2;
  int btn_h = GFX_FONT_H + 4;
  int cur_x = start_x;

  for (int i = 0; i < n; i++) {
    int sel = (i == focus);
    gfx_borderrect(cur_x, btn_y, bw[i], btn_h,
                   sel ? g_default_theme.accent : g_default_theme.item_bg,
                   sel ? g_default_theme.border_light
                       : g_default_theme.border_light);
    gfx_drawstr(cur_x + 4, btn_y + 2, btns[i],
                sel ? g_default_theme.accent_text : g_default_theme.fg,
                sel ? g_default_theme.accent : g_default_theme.item_bg);
    cur_x += bw[i] + gap;
  }
}

static int confirm_run(int wx, int wy, int win_w, int win_h, const char *title,
                       const char **body, int nbody, const char **btns,
                       const int *bw, int n, int gap) {
  int focus = 0;

  while (any_key_pressed()) {
    msleep(20);
    idle();
  }

  for (;;) {
    int sep_y = confirm_draw_frame(wx, wy, win_w, win_h, title, body, nbody);
    confirm_draw_buttons(wx, win_w, sep_y, btns, bw, n, gap, focus);
    gfx_flip();

    if (isKeyPressed(KEY_NSPIRE_LEFT) || isKeyPressed(KEY_NSPIRE_4)) {
      if (focus > 0)
        focus--;
      while (isKeyPressed(KEY_NSPIRE_LEFT) || isKeyPressed(KEY_NSPIRE_4)) {
        msleep(20);
        idle();
      }
    } else if (isKeyPressed(KEY_NSPIRE_RIGHT) || isKeyPressed(KEY_NSPIRE_6)) {
      if (focus < n - 1)
        focus++;
      while (isKeyPressed(KEY_NSPIRE_RIGHT) || isKeyPressed(KEY_NSPIRE_6)) {
        msleep(20);
        idle();
      }
    } else if (isKeyPressed(KEY_NSPIRE_ENTER) ||
               isKeyPressed(KEY_NSPIRE_SPACE) ||
               isKeyPressed(KEY_NSPIRE_CLICK)) {
      while (any_key_pressed()) {
        msleep(20);
        idle();
      }
      return focus;
    } else if (isKeyPressed(KEY_NSPIRE_ESC)) {
      while (any_key_pressed()) {
        msleep(20);
        idle();
      }
      return -1;
    } else {
      msleep(20);
      idle();
    }
  }
}

static void confirm_measure(const char *title, const char **body, int nbody,
                            int btns_w, int *out_win_w, int *out_win_h) {
  int title_chars = title ? (int)strlen(title) : 0;
  int max_body_chars = 0;
  for (int i = 0; i < nbody; i++) {
    int l = body[i] ? (int)strlen(body[i]) : 0;
    if (l > max_body_chars)
      max_body_chars = l;
  }

  int content_w = max_body_chars * GFX_CHAR_W;
  if (title_chars * GFX_CHAR_W > content_w)
    content_w = title_chars * GFX_CHAR_W;
  if (btns_w > content_w)
    content_w = btns_w;

  int win_w = content_w + WIN_H_PAD * 2 + WIN_BORDER * 2;
  if (win_w < WIN_MIN_W)
    win_w = WIN_MIN_W;
  if (win_w > WIN_MAX_W)
    win_w = WIN_MAX_W;

  int body_h = nbody * (GFX_FONT_H + 2);
  int win_h = WIN_TITLE_H + WIN_BODY_PAD + body_h + WIN_BODY_PAD + WIN_BTN_H +
              WIN_BORDER;

  *out_win_w = win_w;
  *out_win_h = win_h;
}

int gfx_window_confirm2(const char *title, const char **body, int nbody,
                        const char *btn0, const char *btn1) {
  const char *btns[2] = {btn0, btn1};
  int bw[2] = {(int)strlen(btn0) * GFX_CHAR_W + 8,
               (int)strlen(btn1) * GFX_CHAR_W + 8};
  int gap = 16;
  int btns_w = bw[0] + gap + bw[1];

  int win_w, win_h;
  confirm_measure(title, body, nbody, btns_w, &win_w, &win_h);

  int wx = (GFX_W - win_w) / 2;
  int wy = (GFX_H - win_h) / 2;
  return confirm_run(wx, wy, win_w, win_h, title, body, nbody, btns, bw, 2,
                     gap);
}

int gfx_window_confirm3(const char *title, const char **body, int nbody,
                        const char *btn0, const char *btn1, const char *btn2) {
  const char *btns[3] = {btn0, btn1, btn2};
  int bw[3] = {(int)strlen(btn0) * GFX_CHAR_W + 8,
               (int)strlen(btn1) * GFX_CHAR_W + 8,
               (int)strlen(btn2) * GFX_CHAR_W + 8};
  int gap = 8;
  int btns_w = bw[0] + gap + bw[1] + gap + bw[2];

  int win_w, win_h;
  confirm_measure(title, body, nbody, btns_w, &win_w, &win_h);

  int wx = (GFX_W - win_w) / 2;
  int wy = (GFX_H - win_h) / 2;
  return confirm_run(wx, wy, win_w, win_h, title, body, nbody, btns, bw, 3,
                     gap);
}

/* --------------------------------------------------------------*/
/* Modular GUI Framework Implementation                         */
/* --------------------------------------------------------------*/

GfxTheme g_default_theme = {
    GFX_COL_BLACK,     GFX_COL_WHITE,     GFX_COL_LIGHT_GREY,
    GFX_COL_DARK_BLUE, GFX_COL_DARK_BLUE, GFX_COL_WHITE,
    GFX_COL_GREEN,     GFX_COL_BLACK,     0x2104u};

/* --------------------------------------------------------------*/
/* Modal panel chrome                                            */
/*                                                               */
/* Every hand-drawn modal in the editor frames itself the same    */
/* way, so the shape lives here once instead of being spelled out */
/* at each call site, where the +3 shadow offset and the +1/-2    */
/* inset are easy to get subtly wrong.                            */
/* --------------------------------------------------------------*/

/* Frame a modal panel at (x,y,w,h): drop shadow, border, and - when title_h
   is positive - the title bar strip.  The caller draws the title text and the
   body, since those differ from dialog to dialog. */
void gfx_panel(int x, int y, int w, int h, int title_h) {
  gfx_fillrect(x + 3, y + 3, w, h, g_default_theme.border_dark);
  gfx_borderrect(x, y, w, h, g_default_theme.bg, g_default_theme.border_light);
  if (title_h > 0)
    gfx_fillrect(x + 1, y + 1, w - 2, title_h, g_default_theme.title_bg);
}

/* Scrollbars are 2 pixels thick with a 4-pixel minimum thumb, matching the
   assembler's scrolling error window so the two programs look like one. */

/* Horizontal scrollbar along the bottom of a panel's list area, for content
   `total` columns wide with `visible` on screen.  Mirrors gfx_scrollbar_v: same
   parameters, other axis.  The track stops short of the right edge so it does
   not run under the vertical bar.  Draws nothing when everything fits. */
void gfx_scrollbar_h(int panel_x, int panel_w, int list_y, int list_h,
                     int total, int visible, int scroll) {
  if (total <= visible)
    return;

  int track_w = panel_w - 6;
  int bar_w = track_w * visible / total;
  if (bar_w < 4)
    bar_w = 4;
  int max_scroll = total - visible;
  int bar_x = panel_x + 1 +
              (track_w - bar_w) * scroll / (max_scroll > 0 ? max_scroll : 1);
  int bar_y = list_y + list_h - 4;

  gfx_fillrect(panel_x + 1, bar_y, track_w, 2, g_default_theme.item_bg);
  gfx_fillrect(bar_x, bar_y, bar_w, 2, g_default_theme.border_light);
}

/* Vertical scrollbar down the right inside edge of a panel, spanning the list
   area [list_y, list_y + list_h).  `total` items with `visible` on screen and
   the list scrolled to `scroll`.  Draws nothing when everything fits. */
void gfx_scrollbar_v(int panel_x, int panel_w, int list_y, int list_h,
                     int total, int visible, int scroll) {
  if (total <= visible)
    return;

  int bar_h = list_h * visible / total;
  if (bar_h < 4)
    bar_h = 4;
  int max_scroll = total - visible;
  int bar_y =
      list_y + (list_h - bar_h) * scroll / (max_scroll > 0 ? max_scroll : 1);
  int bar_x = panel_x + panel_w - 4;

  gfx_fillrect(bar_x, list_y, 2, list_h, g_default_theme.item_bg);
  gfx_fillrect(bar_x, bar_y, 2, bar_h, g_default_theme.border_light);
}

/* --------------------------------------------------------------*/
/* Input Polling (Repeating Nav)                                 */
/* --------------------------------------------------------------*/

#define GFX_REPEAT_DELAY 18
#define GFX_REPEAT_RATE 4

/* Shared auto-repeat gate.  Feed the currently-held action (or `none`);
   returns the action each time it should fire.  one_shot actions fire
   only on the initial press. */
int gfx_repeat_gate(GfxRepeat *st, int action, int none, int one_shot) {
  if (action == none) {
    st->last = none;
    st->timer = 0;
    return none;
  }
  if (action != st->last) {
    st->last = action;
    st->timer = 0;
    return action;
  }
  if (one_shot)
    return none;
  st->timer++;
  if (st->timer < GFX_REPEAT_DELAY)
    return none;
  if ((st->timer - GFX_REPEAT_DELAY) % GFX_REPEAT_RATE != 0)
    return none;
  return action;
}

/*
 * Poll the sideways-scroll keys, paced like the assembler's error window: a
 * step roughly every 40ms for as long as the key is held.
 *
 * These deliberately bypass gfx_repeat_gate, which is tuned for stepping
 * through menu items - a ~290ms lead-in and then 16 steps a second. That is
 * right for moving a selection and far too slow for gliding along a line of
 * text one column at a time. Returns the column delta to apply, or 0 when
 * neither key is down; `page` is the jump Ctrl makes.
 *
 * Only for views that scroll text sideways. The instruction catalog binds
 * left and right to collapsing its tree and must keep reading them through
 * gfx_poll_nav.
 */
int gfx_poll_hscroll(int page) {
  int step = isKeyPressed(KEY_NSPIRE_CTRL) ? page : 1;

  if (isKeyPressed(KEY_NSPIRE_LEFT) || isKeyPressed(KEY_NSPIRE_4)) {
    msleep(40);
    idle();
    return -step;
  }
  if (isKeyPressed(KEY_NSPIRE_RIGHT) || isKeyPressed(KEY_NSPIRE_6)) {
    msleep(40);
    idle();
    return step;
  }
  return 0;
}

NavAction gfx_poll_nav(void) {
  int active = NAV_NONE;

  if (isKeyPressed(KEY_NSPIRE_UP) || isKeyPressed(KEY_NSPIRE_8))
    active = NAV_UP;
  else if (isKeyPressed(KEY_NSPIRE_DOWN) || isKeyPressed(KEY_NSPIRE_2))
    active = NAV_DOWN;
  else if (isKeyPressed(KEY_NSPIRE_LEFT) || isKeyPressed(KEY_NSPIRE_4))
    active = NAV_LEFT;
  else if (isKeyPressed(KEY_NSPIRE_RIGHT) || isKeyPressed(KEY_NSPIRE_6))
    active = NAV_RIGHT;
  else if (isKeyPressed(KEY_NSPIRE_ENTER) || isKeyPressed(KEY_NSPIRE_CLICK) ||
           isKeyPressed(KEY_NSPIRE_SPACE))
    active = NAV_ENTER;
  else if (isKeyPressed(KEY_NSPIRE_ESC))
    active = NAV_ESC;
  else if (isKeyPressed(KEY_NSPIRE_TAB))
    active = NAV_TAB;
  else if (isKeyPressed(KEY_NSPIRE_CAT))
    active = NAV_CAT;

  static GfxRepeat rep = {NAV_NONE, 0};
  int one_shot = (active == NAV_ENTER || active == NAV_ESC ||
                  active == NAV_CAT || active == NAV_TAB);
  return (NavAction)gfx_repeat_gate(&rep, active, NAV_NONE, one_shot);
}
