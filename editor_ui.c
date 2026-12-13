/*
 * editor_ui.c
 * The editor's own modal dialogs: the special-character map, the label list
 * and the generic list picker, with the wrapped-text helper their popups share.
 *
 * Each takes over the screen, runs its own key loop and returns what the user
 * chose.  None of them touches the text buffer, the cursor or any other editor
 * state, which is what lets them live here; acting on the result - inserting
 * it, and any read-only confirmation that implies - remains the caller's job.
 * The ARM language's reference windows share their look (see lang_arm.c).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <keys.h>
#include <libndls.h>

#include "editor_ui.h"
#include "gfx.h"

/* ================================================================
 * Character map picker
 * Ctrl+Cat opens a modal grid of special/ASCII characters.
 * Returns the selected char (>0), or 0 if cancelled.
 * ================================================================ */

static const char charmap_chars[] = "()[]{}<>"
                                    "+-*/\\%^&|~!"
                                    "=<>!?"
                                    ".,;:@#$"
                                    "\"'`"
                                    "_"
                                    "0123456789ABCDEF"
                                    "#@!^";

#define CM_CELL_W (GFX_CHAR_W + 4)
#define CM_CELL_H (GFX_FONT_H + 4)
#define CM_COLS 16
#define CM_WIN_PAD 6
#define CM_TITLE_H 12
#define CM_BTN_H 12

char charmap_pick(void) {
  static char chars[128];
  static int nchars = 0;
  if (nchars == 0) { /* build once */
    for (int i = 0; charmap_chars[i] && nchars < 127; i++) {
      char c = charmap_chars[i];
      int dup = 0;
      for (int j = 0; j < nchars; j++)
        if (chars[j] == c) {
          dup = 1;
          break;
        }
      if (!dup)
        chars[nchars++] = c;
    }
  }

  int nrows = (nchars + CM_COLS - 1) / CM_COLS;
  int grid_w = CM_COLS * CM_CELL_W + CM_WIN_PAD * 2;
  int grid_h = nrows * CM_CELL_H + CM_WIN_PAD * 2;
  int win_w = grid_w + 2;
  int win_h = CM_TITLE_H + grid_h + CM_BTN_H + 2;

  if (win_w > GFX_W - 4)
    win_w = GFX_W - 4;
  if (win_h > GFX_H - 4)
    win_h = GFX_H - 4;

  int wx = (GFX_W - win_w) / 2;
  int wy = (GFX_H - win_h) / 2;
  int gx = wx + 1 + CM_WIN_PAD;
  int gy = wy + 1 + CM_TITLE_H + CM_WIN_PAD;
  int sel = 0;

  while (any_key_pressed())
    msleep(20);

  int redraw = 1;
  for (;;) {
    if (redraw) {
      gfx_panel(wx, wy, win_w, win_h, CM_TITLE_H);
      gfx_drawstr_clipped(wx + 4, wy + 1 + (CM_TITLE_H - GFX_FONT_H) / 2,
                          "Special characters", g_default_theme.title_fg,
                          g_default_theme.title_bg, win_w - 8);
      gfx_fillrect(wx + 1, wy + 1 + CM_TITLE_H, win_w - 2,
                   win_h - CM_TITLE_H - CM_BTN_H - 1, g_default_theme.bg);
      int hy = wy + win_h - CM_BTN_H - 1;
      gfx_hline(wx + 1, hy, win_w - 2, g_default_theme.border_light);
      gfx_fillrect(wx + 1, hy + 1, win_w - 2, CM_BTN_H - 1, g_default_theme.bg);
      gfx_drawstr_clipped(wx + 4, hy + 2,
                          "Arrows:move  Enter:insert  Esc:cancel",
                          g_default_theme.fg, g_default_theme.bg, win_w - 8);

      for (int i = 0; i < nchars; i++) {
        int row = i / CM_COLS;
        int col = i % CM_COLS;
        int cx = gx + col * CM_CELL_W;
        int cy = gy + row * CM_CELL_H;
        int is_sel = (i == sel);
        uint16_t fg = is_sel ? g_default_theme.accent_text : g_default_theme.fg;
        uint16_t cbg =
            is_sel ? g_default_theme.accent : g_default_theme.item_bg;
        gfx_fillrect(cx, cy, CM_CELL_W - 1, CM_CELL_H - 1, cbg);
        int char_x = cx + (CM_CELL_W - 1 - GFX_CHAR_W) / 2;
        int char_y = cy + (CM_CELL_H - 1 - GFX_FONT_H) / 2;
        gfx_drawchar(char_x, char_y, chars[i], fg, cbg);
      }

      {
        char preview[4] = {'\'', chars[sel], '\'', '\0'};
        int px = wx + win_w - 4 - (int)strlen(preview) * GFX_CHAR_W;
        gfx_drawstr(px, wy + 1 + (CM_TITLE_H - GFX_FONT_H) / 2, preview,
                    g_default_theme.accent, g_default_theme.title_bg);
      }

      gfx_flip();
      redraw = 0;
    }

    NavAction nav = gfx_poll_nav();
    if (nav == NAV_NONE) {
      msleep(16);
      idle();
      continue;
    }

    if (nav == NAV_UP) {
      if (sel >= CM_COLS)
        sel -= CM_COLS;
      redraw = 1;
    } else if (nav == NAV_DOWN) {
      if (sel + CM_COLS < nchars)
        sel += CM_COLS;
      else
        sel = nchars - 1;
      redraw = 1;
    } else if (nav == NAV_LEFT) {
      if (sel > 0)
        sel--;
      redraw = 1;
    } else if (nav == NAV_RIGHT) {
      if (sel < nchars - 1)
        sel++;
      redraw = 1;
    } else if (nav == NAV_ENTER) {
      while (any_key_pressed())
        msleep(20);
      return chars[sel];
    } else if (nav == NAV_ESC) {
      while (any_key_pressed())
        msleep(20);
      return 0;
    }
  }
}

/* ================================================================
 * Wrapped popup text
 * ================================================================ */

int ui_draw_wrapped(const char *text, int wx, int ty, int max_w,
                                   int max_lines, uint16_t fg, uint16_t bg) {
  int line_chars = max_w / GFX_CHAR_W;
  if (line_chars < 1)
    line_chars = 1;
  int pos = 0, nlines = 0;
  int len = (int)strlen(text);
  while (pos < len && nlines < max_lines) {
    int take = len - pos;
    if (take > line_chars) {
      take = line_chars;
      while (take > 1 && text[pos + take - 1] != ' ')
        take--;
      if (take <= 1)
        take = line_chars;
    }
    while (take > 0 && text[pos] == ' ') {
      pos++;
      take--;
    }
    char linebuf[128];
    int copy = take < 127 ? take : 127;
    strncpy(linebuf, text + pos, copy);
    linebuf[copy] = '\0';
    gfx_drawstr_clipped(wx, ty + nlines * GFX_FONT_H, linebuf, fg, bg, max_w);
    pos += take;
    nlines++;
  }
  return nlines;
}


/* ================================================================
 * Label browser
 * ================================================================ */

#define LBL_WIN_X 20
#define LBL_WIN_Y 10
#define LBL_WIN_W (GFX_W - 40)
#define LBL_WIN_H (GFX_H - 20)
#define LBL_TITLE_H 12
#define LBL_HINT_H 11
#define LBL_ROW_H 10
#define LBL_LIST_Y (LBL_WIN_Y + 1 + LBL_TITLE_H)
#define LBL_LIST_H (LBL_WIN_H - LBL_TITLE_H - LBL_HINT_H - 2)
#define LBL_ROWS_VIS (LBL_LIST_H / LBL_ROW_H)

static void labels_draw(const LabelEntry *labels, int n, int sel,
                        int scroll) {
  uint16_t WIN_BG = g_default_theme.bg;
  uint16_t WIN_FG = g_default_theme.fg;
  uint16_t TIT_BG = g_default_theme.title_bg;
  uint16_t TIT_FG = g_default_theme.title_fg;
  uint16_t SEL_BG = g_default_theme.accent;
  uint16_t SEL_FG = g_default_theme.accent_text;
  uint16_t DIM_FG = g_default_theme.border_light;
  uint16_t BORDER = g_default_theme.border_light;

  gfx_panel(LBL_WIN_X, LBL_WIN_Y, LBL_WIN_W, LBL_WIN_H, LBL_TITLE_H);

  /* labels from other files say so: the count is the program's */
  int elsewhere = 0;
  for (int i = 0; i < n && !elsewhere; i++)
    elsewhere = labels[i].where != NULL;
  char title[48];
  snprintf(title, sizeof(title), "Labels  (%d %s)", n,
           elsewhere ? "in program" : "defined");
  gfx_drawstr_clipped(LBL_WIN_X + 4,
                      LBL_WIN_Y + 1 + (LBL_TITLE_H - GFX_FONT_H) / 2, title,
                      TIT_FG, TIT_BG, LBL_WIN_W - 8);

  if (n == 0) {
    gfx_fillrect(LBL_WIN_X + 1, LBL_LIST_Y, LBL_WIN_W - 2,
                 LBL_WIN_H - LBL_TITLE_H - LBL_HINT_H - 2, WIN_BG);
    gfx_drawstr_clipped(LBL_WIN_X + 8, LBL_LIST_Y + 10,
                        "No labels defined in this file.", DIM_FG, WIN_BG,
                        LBL_WIN_W - 16);
  }

  for (int vi = 0; vi < LBL_ROWS_VIS; vi++) {
    int ri = scroll + vi;
    int row_y = LBL_LIST_Y + vi * LBL_ROW_H;

    if (ri >= n) {
      gfx_fillrect(LBL_WIN_X + 1, row_y, LBL_WIN_W - 2, LBL_ROW_H, WIN_BG);
      continue;
    }

    int is_sel = (ri == sel);
    uint16_t bg = is_sel ? SEL_BG : WIN_BG;
    uint16_t fg = is_sel ? SEL_FG : WIN_FG;
    uint16_t lfg = is_sel ? SEL_FG : DIM_FG;

    gfx_fillrect(LBL_WIN_X + 1, row_y, LBL_WIN_W - 2, LBL_ROW_H, bg);

    /* where it is: its line here, or file:line for another file, clipped to
       half the row so the name always shows */
    char lnbuf[80];
    if (labels[ri].where)
      snprintf(lnbuf, sizeof(lnbuf), "%s:%d", labels[ri].where,
               labels[ri].line + 1);
    else
      snprintf(lnbuf, sizeof(lnbuf), "Ln %d", labels[ri].line + 1);
    int lnw = (int)strlen(lnbuf) * GFX_CHAR_W;
    if (lnw > LBL_WIN_W / 2)
      lnw = LBL_WIN_W / 2;
    gfx_drawstr_clipped(LBL_WIN_X + 4, row_y + 1, labels[ri].name, fg, bg,
                        LBL_WIN_W - 18 - lnw);
    gfx_drawstr_clipped(LBL_WIN_X + LBL_WIN_W - 6 - lnw, row_y + 1, lnbuf, lfg,
                        bg, lnw);
  }

  gfx_scrollbar_v(LBL_WIN_X, LBL_WIN_W, LBL_LIST_Y, LBL_LIST_H, n,
                  LBL_ROWS_VIS, scroll);

  int hy = LBL_WIN_Y + LBL_WIN_H - LBL_HINT_H - 1;
  gfx_hline(LBL_WIN_X + 1, hy, LBL_WIN_W - 2, BORDER);
  gfx_fillrect(LBL_WIN_X + 1, hy + 1, LBL_WIN_W - 2, LBL_HINT_H - 1, WIN_BG);
  gfx_drawstr_clipped(LBL_WIN_X + 4, hy + 2, "Enter:jump  Esc:close", WIN_FG,
                      WIN_BG, LBL_WIN_W - 8);

  gfx_flip();
}

/*
 * Modal label list.  `labels` is the table the editor scanned from the buffer;
 * `cur_line` is the line the cursor sits on, used to pre-select the nearest
 * label.  Returns the index of the chosen label, or -1 when cancelled - moving
 * the cursor is the caller's job.
 */
int label_pick(const LabelEntry *labels, int n, int cur_line) {
  int sel = 0;
  int scroll = 0;

  if (n > 0) {
    /* the nearest label of the open file; other files' lines say nothing
       about where the cursor is */
    int best = 0, bestd = -1;
    for (int i = 0; i < n; i++) {
      if (labels[i].where)
        continue;
      int d = abs(labels[i].line - cur_line);
      if (bestd < 0 || d < bestd) {
        bestd = d;
        best = i;
      }
    }
    sel = best;
    scroll = sel - LBL_ROWS_VIS / 2;
    if (scroll < 0)
      scroll = 0;
    if (scroll > n - LBL_ROWS_VIS && n > LBL_ROWS_VIS)
      scroll = n - LBL_ROWS_VIS;
  }

  while (any_key_pressed())
    msleep(20);
  labels_draw(labels, n, sel, scroll);

  for (;;) {
    NavAction nav = gfx_poll_nav();
    if (nav == NAV_NONE) {
      msleep(16);
      idle();
      continue;
    }

    if (nav == NAV_ESC) {
      while (any_key_pressed())
        msleep(20);
      return -1;
    } else if (nav == NAV_UP) {
      if (sel > 0) {
        sel--;
        if (sel < scroll)
          scroll = sel;
      }
    } else if (nav == NAV_DOWN) {
      if (sel < n - 1) {
        sel++;
        if (sel >= scroll + LBL_ROWS_VIS)
          scroll = sel - LBL_ROWS_VIS + 1;
      }
    } else if (nav == NAV_ENTER) {
      while (any_key_pressed())
        msleep(20);
      return n > 0 ? sel : -1;
    }
    labels_draw(labels, n, sel, scroll);
  }
}

/* ================================================================
 * Generic list picker
 *
 * A scrollable list of pre-formatted rows that returns the chosen index.
 * Used for anything whose result is "pick one of these places": label
 * references now, the diagnostics panel next.  The callers format their own
 * rows, which is what lets one widget serve lists whose columns differ.
 *
 * Deliberately plain - up, down, Enter, Esc.  The catalog and syscall pickers
 * are not built on this and should not be: their left/right keys mean
 * different things (collapsing a tree, scrolling text sideways), and folding
 * those into one widget would cost more than the duplication saves.
 * ================================================================ */

#define LP_WIN_X 14
#define LP_WIN_Y 8
#define LP_WIN_W (GFX_W - 28)
#define LP_WIN_H (GFX_H - 16)
#define LP_TITLE_H 12
#define LP_HINT_H 11
#define LP_ROW_H 10
#define LP_LIST_Y (LP_WIN_Y + 1 + LP_TITLE_H)
#define LP_LIST_H (LP_WIN_H - LP_TITLE_H - LP_HINT_H - 2)
#define LP_ROWS_VIS (LP_LIST_H / LP_ROW_H)

/* Columns of row text the window can show at once. */
#define LP_VIS_COLS ((LP_WIN_W - 10) / GFX_CHAR_W)

static void list_draw(const char *title, const char *const *rows,
                      const char *actionable, int n, int sel, int scroll,
                      int hscroll, int longest, const char *hint) {
  const uint16_t BG = g_default_theme.bg;
  const uint16_t FG = g_default_theme.fg;
  const uint16_t DIM = g_default_theme.border_light;

  gfx_panel(LP_WIN_X, LP_WIN_Y, LP_WIN_W, LP_WIN_H, LP_TITLE_H);
  gfx_drawstr_clipped(LP_WIN_X + 4,
                      LP_WIN_Y + 1 + (LP_TITLE_H - GFX_FONT_H) / 2, title,
                      g_default_theme.title_fg, g_default_theme.title_bg,
                      LP_WIN_W - 8);

  if (n == 0)
    gfx_drawstr_clipped(LP_WIN_X + 8, LP_LIST_Y + 10, "Nothing to show.", DIM,
                        BG, LP_WIN_W - 16);

  for (int vi = 0; vi < LP_ROWS_VIS; vi++) {
    int ri = scroll + vi;
    int row_y = LP_LIST_Y + vi * LP_ROW_H;
    if (ri >= n) {
      gfx_fillrect(LP_WIN_X + 1, row_y, LP_WIN_W - 2, LP_ROW_H, BG);
      continue;
    }
    int is_sel = (ri == sel);
    /* Rows the caller marked unactionable are dimmed but still shown: they
       are context, not choices. */
    int on = !actionable || actionable[ri];
    uint16_t bg = is_sel ? g_default_theme.accent : BG;
    uint16_t fg = is_sel ? g_default_theme.accent_text : (on ? FG : DIM);
    gfx_fillrect(LP_WIN_X + 1, row_y, LP_WIN_W - 2, LP_ROW_H, bg);
    /* Scrolled sideways by advancing into the row; past its end there is
       simply nothing left to show. */
    int rlen = (int)strlen(rows[ri]);
    const char *text = hscroll < rlen ? rows[ri] + hscroll : "";
    gfx_drawstr_clipped(LP_WIN_X + 4, row_y + 1, text, fg, bg, LP_WIN_W - 10);
  }

  gfx_scrollbar_v(LP_WIN_X, LP_WIN_W, LP_LIST_Y, LP_LIST_H, n, LP_ROWS_VIS,
                  scroll);
  gfx_scrollbar_h(LP_WIN_X, LP_WIN_W, LP_LIST_Y, LP_LIST_H, longest,
                  LP_VIS_COLS, hscroll);

  int hy = LP_WIN_Y + LP_WIN_H - LP_HINT_H - 1;
  gfx_hline(LP_WIN_X + 1, hy, LP_WIN_W - 2, g_default_theme.border_light);
  gfx_fillrect(LP_WIN_X + 1, hy + 1, LP_WIN_W - 2, LP_HINT_H - 1, BG);
  gfx_drawstr_clipped(LP_WIN_X + 4, hy + 2, hint, FG, BG, LP_WIN_W - 8);
  gfx_flip();
}

int list_pick(const char *title, const char *const *rows,
              const char *actionable, int n, int initial, const char *hint) {
  int sel = (initial > 0 && initial < n) ? initial : 0;
  int scroll = sel - LP_ROWS_VIS / 2;
  if (scroll < 0)
    scroll = 0;
  if (scroll > n - LP_ROWS_VIS && n > LP_ROWS_VIS)
    scroll = n - LP_ROWS_VIS;

  /* Rows are often wider than the window - a diagnostic message, or a line of
     source - so allow scrolling sideways as far as the longest one needs. */
  int longest = 0;
  for (int i = 0; i < n; i++) {
    int l = (int)strlen(rows[i]);
    if (l > longest)
      longest = l;
  }
  int max_hscroll = longest - LP_VIS_COLS;
  if (max_hscroll < 0)
    max_hscroll = 0;
  int hscroll = 0;

  while (any_key_pressed())
    msleep(20);
  list_draw(title, rows, actionable, n, sel, scroll, hscroll, longest, hint);

  for (;;) {
    /* Sideways scrolling is polled first and at its own pace, so holding the
       key glides along the text instead of stepping at the menu rate. */
    if (max_hscroll > 0) {
      int dx = gfx_poll_hscroll(LP_VIS_COLS);
      if (dx) {
        hscroll += dx;
        if (hscroll < 0)
          hscroll = 0;
        if (hscroll > max_hscroll)
          hscroll = max_hscroll;
        list_draw(title, rows, actionable, n, sel, scroll, hscroll, longest,
                  hint);
        continue;
      }
    }

    NavAction nav = gfx_poll_nav();
    if (nav == NAV_NONE) {
      msleep(16);
      idle();
      continue;
    }

    if (nav == NAV_ESC) {
      while (any_key_pressed())
        msleep(20);
      return -1;
    } else if (nav == NAV_UP) {
      if (sel > 0) {
        sel--;
        if (sel < scroll)
          scroll = sel;
      }
    } else if (nav == NAV_DOWN) {
      if (sel < n - 1) {
        sel++;
        if (sel >= scroll + LP_ROWS_VIS)
          scroll = sel - LP_ROWS_VIS + 1;
      }
    } else if (nav == NAV_ENTER) {
      while (any_key_pressed())
        msleep(20);
      if (n == 0 || (actionable && !actionable[sel]))
        return -1; /* nothing to act on */
      return sel;
    }
    list_draw(title, rows, actionable, n, sel, scroll, hscroll, longest, hint);
  }
}
