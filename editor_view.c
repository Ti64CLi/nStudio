/*
 * editor_view.c
 * Drawing the editor: the text with its gutter, the cursor and selection,
 * and the status line, including the transient message that scrolls when it
 * is wider than the screen.  Part of the editor (editor_int.h).
 */

#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "settings.h"
#include "syntax.h"
#include "util.h"
#include "editor_int.h"

/* ================================================================
 * Colours: mapped to the UI settings
 * ================================================================ */
#define C_BG settings_col(g_settings.ui_bg)
#define C_FG settings_col(g_settings.ui_fg)
#define C_GUTTER_BG settings_col(g_settings.ui_item_bg)
#define C_GUTTER_FG settings_col(g_settings.syn.comment)
#define C_CURSOR_BG settings_col(g_settings.ui_fg)
#define C_CURSOR_FG settings_col(g_settings.ui_bg)
#define C_CURLINE_BG settings_col(g_settings.ui_item_bg)
#define C_STATUS_BG settings_col(g_settings.ui_title_bg)
#define C_STATUS_FG settings_col(g_settings.ui_title_fg)
#define C_MODIFIED settings_col(g_settings.syn.label)

/* ================================================================
 * Status line
 * ================================================================ */
#define STATUS_SCROLL_PAUSE 60 /* ticks at each end: a little over a second */
#define STATUS_SCROLL_MARGIN 2 /* pixels left clear after the last character */

/* How far the status message has to travel to show its end: the pixels of it
   that do not fit on the screen, or 0 when it all does. */
static int status_overflow(void) {
  int over = (int)strlen(g_status.text) * GFX_CHAR_W - GFX_W;
  return over > 0 ? over + STATUS_SCROLL_MARGIN : 0;
}

/* Draw the status message, shifted to where its scroll has got to.  A new
   message starts from its beginning. */
static void status_draw_message(void) {
  int sy = GFX_H - STATUS_H;

  if (strcmp(g_status.shown, g_status.text) != 0) {
    snprintf(g_status.shown, sizeof(g_status.shown), "%s", g_status.text);
    g_status.tick = 0;
  }
  g_status.off =
      scroll_bounce(status_overflow(), STATUS_SCROLL_PAUSE, g_status.tick);

  gfx_fillrect(0, sy, GFX_W, STATUS_H, C_STATUS_BG);

  /* from the first character still on screen, which may be cut on the left */
  int x = -(g_status.off % GFX_CHAR_W);
  gfx_set_clip(0, sy, GFX_W, STATUS_H);
  for (const char *p = g_status.text + g_status.off / GFX_CHAR_W;
       *p && x < GFX_W; p++)
    x += gfx_drawchar(x, sy + 1, *p, g_default_theme.accent, C_STATUS_BG);
  gfx_clear_clip();
}

/*
 * One step of the status message's scroll, taken each time the editor finds
 * no key down.  Returns whether the bar was redrawn and the screen is to be
 * updated - only when the message has moved, so nothing is drawn for one that
 * fits, or while a long one rests at either end.
 */
int status_scroll_step(void) {
  if (!g_status.text[0] || strcmp(g_status.shown, g_status.text) != 0)
    return 0; /* none, or one not drawn yet: the next full redraw starts it */

  int over = status_overflow();
  if (over == 0)
    return 0;

  g_status.tick++;
  if (scroll_bounce(over, STATUS_SCROLL_PAUSE, g_status.tick) == g_status.off)
    return 0;

  status_draw_message();
  return 1;
}

void render_editor_core(void) {
  int visible = num_lines - g_view.scroll_row;
  if (visible > ROWS_VIS)
    visible = ROWS_VIS;

  for (int r = 0; r < ROWS_VIS; r++) {
    int row = g_view.scroll_row + r;
    int py = EDIT_Y + r * GFX_FONT_H;
    int is_cur = (row == g_view.cursor_row);
    uint16_t bg = is_cur ? C_CURLINE_BG : C_BG;

    gfx_fillrect(0, py, GUTTER_PX, GFX_FONT_H, C_GUTTER_BG);
    if (row < num_lines) {
      char gnum[12];
      snprintf(gnum, sizeof(gnum), "%4d", row + 1);
      gfx_drawstr(0, py, gnum, is_cur ? C_FG : C_GUTTER_FG, C_GUTTER_BG);
    }

    if (row < num_lines) {
      extract_line(row);
      render_line_highlighted(g_prog.lang, line_scratch, EDIT_X, py, bg,
                              g_view.scroll_col, EDIT_W);
    } else {
      gfx_fillrect(EDIT_X, py, EDIT_W, GFX_FONT_H, C_BG);
    }
  }

  {
    int text_bottom = EDIT_Y + ROWS_VIS * GFX_FONT_H;
    int status_top = GFX_H - STATUS_H;
    if (text_bottom < status_top)
      gfx_fillrect(0, text_bottom, GFX_W, status_top - text_bottom, C_BG);
  }

  /* Selection highlight pass:
   Overdraw characters inside [sel_lo, sel_hi) with the selection colours. */
  if (sel_active_flag()) {
    int lo = sel_lo(), hi = sel_hi();
    uint16_t SEL_BG = g_default_theme.accent;
    uint16_t SEL_FG = g_default_theme.accent_text;

    for (int r = 0; r < ROWS_VIS; r++) {
      int row = g_view.scroll_row + r;
      if (row >= num_lines)
        break;

      int row_start = line_starts[row];
      int ll = line_len(&g_doc.buf, row);
      int py = EDIT_Y + r * GFX_FONT_H;

      int row_end = row_start + ll; /* exclusive; newline not included */
      if (lo >= row_end + 1 || hi <= row_start)
        continue;

      extract_line(row);
      /* extract_line truncates to the scratch buffer size; never read
         line_scratch beyond what was actually extracted. */
      int avail = (int)strlen(line_scratch);
      for (int col = 0; col < avail; col++) {
        int buf_pos = row_start + col;
        if (buf_pos < lo || buf_pos >= hi)
          continue;
        int scr_col = col - g_view.scroll_col;
        if (scr_col < 0 || scr_col >= COLS_VIS)
          continue;
        int cx = EDIT_X + scr_col * GFX_CHAR_W;
        gfx_drawchar(cx, py, line_scratch[col], SEL_FG, SEL_BG);
      }
      if (hi > row_end) {
        int scr_col = ll - g_view.scroll_col;
        if (scr_col >= 0 && scr_col < COLS_VIS) {
          int cx = EDIT_X + scr_col * GFX_CHAR_W;
          gfx_fillrect(cx, py, GFX_CHAR_W, GFX_FONT_H, SEL_BG);
        }
      }
    }
  }

  int cur_screen_row = g_view.cursor_row - g_view.scroll_row;
  int cur_screen_col = g_view.cursor_col - g_view.scroll_col;
  if (cur_screen_row >= 0 && cur_screen_row < ROWS_VIS && cur_screen_col >= 0 &&
      cur_screen_col < COLS_VIS) {
    int cx = EDIT_X + cur_screen_col * GFX_CHAR_W;
    int cy = cur_screen_row * GFX_FONT_H;
    char ch = ' ';
    if (g_view.cursor_col < line_len(&g_doc.buf, g_view.cursor_row))
      ch = gb_get(&g_doc.buf, g_view.cursor_pos);
    gfx_drawchar(cx, cy, ch, C_CURSOR_FG, C_CURSOR_BG);
  }

  {
    int sy = GFX_H - STATUS_H;
    char status[600];

    const char *fname;
    if (g_doc.path[0] == '\0') {
      fname = "Untitled";
    } else {
      fname = strrchr(g_doc.path, '/');
      fname = fname ? fname + 1 : g_doc.path;
    }

    if (g_status.text[0]) {
      /* A transient message (e.g. the first assemble error) takes over the
         status bar until the next keypress. */
      status_draw_message();
    } else {
      gfx_fillrect(0, sy, GFX_W, STATUS_H, C_STATUS_BG);
      snprintf(status, sizeof(status), " %s%s%s  Ln %d/%d  Col %d  %s", fname,
               g_doc.modified ? "*" : "", g_doc.readonly ? " [RO]" : "",
               g_view.cursor_row + 1, num_lines, g_view.cursor_col + 1,
               g_doc.crlf ? "CRLF" : "LF");
      gfx_drawstr_clipped(0, sy + 1, status,
                          g_doc.modified ? C_MODIFIED : C_STATUS_FG,
                          C_STATUS_BG, GFX_W);
    }
  }
}

void render_all(void) {
  render_editor_core();
  gfx_flip();
}

/* Say that the program's language offers no such command. */
void not_offered(void) {
  snprintf(g_status.text, sizeof(g_status.text),
           " Not available for this kind of file");
}
