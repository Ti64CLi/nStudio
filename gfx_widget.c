/*
 * gfx_widget.c
 * The window toolkit behind the Preferences window: widgets (labels,
 * headings, buttons, toggles, numbers, dropdowns, text fields) laid out in a
 * scrolling window, and the loop that runs it (gfx_window_exec).  The drawing
 * primitives and the simpler dialogs are gfx.c's.
 */

#include <libndls.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

/* The theme a widget is drawn in: its own, else its window's, else the
   default one. */
static GfxTheme *resolve_theme(GfxWindow *win, GfxWidget *w) {
  if (w && w->theme)
    return w->theme;
  if (win && win->theme)
    return win->theme;
  return &g_default_theme;
}

/* A dropdown's list of choices, opened over the window. */
static int gfx_popup_dropdown(int dx, int dy, int dw, const char **opts,
                              int nopts, int current_sel, GfxTheme *th) {
  int item_h = GFX_FONT_H + 4;
  int max_vis = 6;
  if (nopts < max_vis)
    max_vis = nopts;
  int dh = max_vis * item_h + 2;
  if (dy + dh > GFX_H - 2) {
    int possible_vis = (GFX_H - dy - 4) / item_h;
    if (possible_vis >= 3) {
      max_vis = possible_vis;
      dh = max_vis * item_h + 2;
    } else {
      dy = GFX_H - dh - 4;
    }
  }
  if (dy < 2) {
    dy = 2;
    max_vis = (GFX_H - 6) / item_h;
    if (nopts < max_vis)
      max_vis = nopts;
    dh = max_vis * item_h + 2;
  }

  int scroll = 0;
  if (current_sel >= max_vis)
    scroll = current_sel - max_vis + 1;
  int sel = current_sel;
  int has_scrollbar = (nopts > max_vis);
  int inner_w = has_scrollbar ? (dw - 8) : (dw - 2);

  while (any_key_pressed())
    msleep(20);

  int redraw = 1;
  for (;;) {
    if (redraw) {
      gfx_fillrect(dx + 3, dy + 3, dw, dh, g_default_theme.border_dark);
      gfx_borderrect(dx, dy, dw, dh, th->bg, th->border_light);

      for (int i = 0; i < max_vis; i++) {
        int idx = scroll + i;
        if (idx >= nopts)
          break;
        int iy = dy + 1 + i * item_h;
        uint16_t bg = (idx == sel) ? th->accent : th->bg;
        uint16_t fg = (idx == sel) ? th->accent_text : th->fg;

        gfx_fillrect(dx + 1, iy, inner_w, item_h, bg);
        gfx_drawstr_clipped(dx + 4, iy + 2, opts[idx], fg, bg, inner_w - 6);
        if (has_scrollbar)
          gfx_fillrect(dx + 1 + inner_w, iy, 2, item_h, th->bg);
      }

      if (has_scrollbar) {
        int sb_x = dx + dw - 5;
        int sb_y_start = dy + 1;
        int sb_total_h = dh - 2;
        int bar_h = (sb_total_h * max_vis) / nopts;
        if (bar_h < 4)
          bar_h = 4;
        int bar_y =
            sb_y_start + ((sb_total_h - bar_h) * scroll) / (nopts - max_vis);
        gfx_fillrect(sb_x, sb_y_start, 2, sb_total_h, th->item_bg);
        gfx_fillrect(sb_x, bar_y, 2, bar_h, th->border_light);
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
      if (sel > 0)
        sel--;
      if (sel < scroll)
        scroll = sel;
      redraw = 1;
    } else if (nav == NAV_DOWN) {
      if (sel < nopts - 1)
        sel++;
      if (sel >= scroll + max_vis)
        scroll = sel - max_vis + 1;
      redraw = 1;
    } else if (nav == NAV_ENTER) {
      while (any_key_pressed())
        msleep(20);
      return sel;
    } else if (nav == NAV_ESC) {
      while (any_key_pressed())
        msleep(20);
      return current_sel;
    }
  }
}

/* --------------------------------------------------------------*/
/* Widget Implementations                                       */
/* --------------------------------------------------------------*/

static void lbl_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  (void)foc;
  GfxTheme *th = resolve_theme(win, w);
  gfx_drawstr_clipped(x, y + (w->h - GFX_FONT_H) / 2, (const char *)w->data,
                      th->fg, th->bg, w->w);
}
GfxWidget *widget_create_label(int x, int y, int w, int h, const char *text) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = (void *)text;
  wg->draw = lbl_draw;
  wg->focusable = 0;
  wg->disabled = 0;
  return wg;
}

static void heading_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  (void)foc;
  GfxTheme *th = resolve_theme(win, w);

  int ty = y + (w->h - GFX_FONT_H) / 2;
  gfx_drawstr(x, ty, (const char *)w->data, th->accent, th->bg);

  int tw = strlen((const char *)w->data) * GFX_CHAR_W;
  int line_x = x + tw + 6;
  int line_w = w->w - tw - 6;

  if (line_w > 0) {
    int line_y = y + w->h / 2;
    gfx_hline(line_x, line_y, line_w, th->item_bg);
  }
}

GfxWidget *widget_create_heading(int x, int y, int w, int h, const char *text) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = (void *)text;
  wg->draw = heading_draw;
  wg->focusable = 0;
  wg->disabled = 0;
  return wg;
}

static void btn_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  GfxTheme *th = resolve_theme(win, w);
  uint16_t bg = foc ? th->accent : th->item_bg;
  uint16_t fg = foc ? th->accent_text : th->fg;
  uint16_t border = foc ? th->accent : th->border_light;

  if (w->disabled) {
    bg = th->bg;
    fg = th->border_dark;
    border = th->border_dark;
  }

  gfx_borderrect(x, y + (w->h - GFX_FONT_H - 8) / 2, w->w, GFX_FONT_H + 8, bg,
                 border);

  int tw = strlen((const char *)w->data) * GFX_CHAR_W;
  int max_tw = w->w - 4;
  if (tw > max_tw) {
    tw = max_tw;
  }

  int tx = x + (w->w - tw) / 2;
  int ty = y + (w->h - GFX_FONT_H) / 2;

  gfx_drawstr_clipped(tx, ty, (const char *)w->data, fg, bg, tw);
}
static int btn_input(GfxWindow *win, GfxWidget *w, NavAction nav) {
  (void)win;
  if (w->disabled)
    return 0;
  if (nav == NAV_ENTER) {
    while (any_key_pressed())
      msleep(20);
    return 2;
  }
  return 0;
}
GfxWidget *widget_create_button(int x, int y, int w, int h, const char *label) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = (void *)label;
  wg->draw = btn_draw;
  wg->input = btn_input;
  wg->focusable = 1;
  return wg;
}

static void tog_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  GfxTheme *th = resolve_theme(win, w);
  int val = *(int *)w->data;
  if (foc)
    gfx_fillrect(x - 2, y - 2, w->w + 4, w->h + 4, th->item_bg);
  int sw_w = 30, sw_h = 14;
  int sw_y = y + (w->h - sw_h) / 2;
  gfx_borderrect(x, sw_y, sw_w, sw_h, val ? th->accent : th->item_bg,
                 th->border_light);
  int thumb_x = val ? (x + sw_w - 12) : (x + 2);
  gfx_borderrect(thumb_x, sw_y + 2, 10, 10, th->border_light, th->border_dark);
  gfx_drawstr(x + sw_w + 6, y + (w->h - GFX_FONT_H) / 2, val ? "ON" : "OFF",
              val ? th->fg : th->border_light, foc ? th->item_bg : th->bg);
}
static int tog_input(GfxWindow *win, GfxWidget *w, NavAction nav) {
  (void)win;
  if (nav == NAV_LEFT) {
    *(int *)w->data = 0;
    return 1;
  }
  if (nav == NAV_RIGHT) {
    *(int *)w->data = 1;
    return 1;
  }
  if (nav == NAV_ENTER) {
    *(int *)w->data = !(*(int *)w->data);
    return 1;
  }
  return 0;
}
GfxWidget *widget_create_toggle(int x, int y, int w, int h, int *val_ptr) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = val_ptr;
  wg->draw = tog_draw;
  wg->input = tog_input;
  wg->focusable = 1;
  return wg;
}

static void num_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  GfxTheme *th = resolve_theme(win, w);
  int val = *(int *)w->data;
  char buf[32];
  snprintf(buf, sizeof(buf), "< %d >", val);
  if (foc)
    gfx_fillrect(x - 2, y - 2, w->w + 4, w->h + 4, th->item_bg);
  gfx_drawstr_clipped(x, y + (w->h - GFX_FONT_H) / 2, buf,
                      foc ? th->accent : th->fg, foc ? th->item_bg : th->bg,
                      w->w);
}
static int num_input(GfxWindow *win, GfxWidget *w, NavAction nav) {
  (void)win;
  int *v = (int *)w->data;
  if (nav == NAV_LEFT) {
    if (*v > w->min_val)
      (*v)--;
    return 1;
  }
  if (nav == NAV_RIGHT) {
    if (*v < w->max_val)
      (*v)++;
    return 1;
  }
  return 0;
}
GfxWidget *widget_create_number(int x, int y, int w, int h, int *val_ptr,
                                int min_v, int max_v) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = val_ptr;
  wg->min_val = min_v;
  wg->max_val = max_v;
  wg->draw = num_draw;
  wg->input = num_input;
  wg->focusable = 1;
  return wg;
}

static void drop_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  GfxTheme *th = resolve_theme(win, w);
  int val = *(int *)w->data;
  const char **opts = (const char **)w->extra;
  gfx_borderrect(x, y + (w->h - GFX_FONT_H - 4) / 2, w->w, GFX_FONT_H + 4,
                 foc ? th->item_bg : th->bg, th->border_light);
  gfx_drawstr_clipped(x + 4, y + (w->h - GFX_FONT_H) / 2, opts[val],
                      foc ? th->accent : th->fg, foc ? th->item_bg : th->bg,
                      w->w - 16);
  gfx_drawstr(x + w->w - 10, y + (w->h - GFX_FONT_H) / 2, "v", th->border_light,
              foc ? th->item_bg : th->bg);
}
static int drop_input(GfxWindow *win, GfxWidget *w, NavAction nav) {
  if (nav == NAV_ENTER) {
    GfxTheme *th = resolve_theme(win, w);
    int abs_x = win->x + 1 + w->x;
    int abs_y =
        win->y + 1 + 13 + w->y - win->scroll_y + (w->h - GFX_FONT_H - 4) / 2;
    *(int *)w->data =
        gfx_popup_dropdown(abs_x, abs_y, w->w, (const char **)w->extra,
                           w->max_len, *(int *)w->data, th);
    return 1;
  }
  return 0;
}
GfxWidget *widget_create_dropdown(int x, int y, int w, int h, int *val_ptr,
                                  const char **opts, int nopts) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = val_ptr;
  wg->extra = (void *)opts;
  wg->max_len = nopts;
  wg->draw = drop_draw;
  wg->input = drop_input;
  wg->focusable = 1;
  return wg;
}

static void text_draw(GfxWindow *win, GfxWidget *w, int x, int y, int foc) {
  GfxTheme *th = resolve_theme(win, w);
  char *str = (char *)w->data;
  gfx_borderrect(x, y + (w->h - GFX_FONT_H - 4) / 2, w->w, GFX_FONT_H + 4,
                 foc ? th->item_bg : th->bg, th->border_light);
  gfx_drawstr_clipped(x + 4, y + (w->h - GFX_FONT_H) / 2, str,
                      foc ? th->accent : th->fg, foc ? th->item_bg : th->bg,
                      w->w - 8);
}
static int text_input(GfxWindow *win, GfxWidget *w, NavAction nav) {
  (void)win;
  if (nav == NAV_ENTER) {
    gfx_input_filename("Edit Value", (const char *)w->extra, (char *)w->data,
                       w->max_len);
    return 1;
  }
  return 0;
}
GfxWidget *widget_create_text(int x, int y, int w, int h, char *buf_ptr,
                              int max_len, const char *prompt) {
  GfxWidget *wg = calloc(1, sizeof(GfxWidget));
  if (!wg)
    return NULL;
  wg->x = x;
  wg->y = y;
  wg->w = w;
  wg->h = h;
  wg->data = buf_ptr;
  wg->max_len = max_len;
  wg->extra = (void *)prompt;
  wg->draw = text_draw;
  wg->input = text_input;
  wg->focusable = 1;
  return wg;
}

/* --------------------------------------------------------------*/
/* Window Manager Execution Loop                                */
/* --------------------------------------------------------------*/
int gfx_window_exec(GfxWindow *win) {
  GfxTheme *wTheme = resolve_theme(win, NULL);
  int win_border = 1, win_title_h = 13, win_h_pad = 8;
  int body_top = win->y + win_border + win_title_h;
  int inner_w = win->w - win_border * 2;
  int body_h = win->h - win_border - win_title_h - win_border;
  int last_focused_idx = -1;

  while (any_key_pressed())
    msleep(20);

  int redraw = 1;
  for (;;) {
    if (redraw) {
      if (win->on_tick)
        win->on_tick(win);

      /* Clear the whole screen first so remnants of a sub-dialog
         (alert, file browser) that overlapped the backdrop are erased. */
      gfx_fillrect(0, 0, GFX_W, GFX_H, wTheme->bg);

      gfx_fillrect(win->x + 3, win->y + 3, win->w, win->h,
                   g_default_theme.border_dark);
      gfx_borderrect(win->x, win->y, win->w, win->h, wTheme->border_light,
                     wTheme->border_dark);
      gfx_fillrect(win->x + win_border, win->y + win_border, inner_w,
                   win_title_h, wTheme->title_bg);

      if (win->title) {
        gfx_drawstr_clipped(
            win->x + win_h_pad,
            win->y + win_border + (win_title_h - GFX_FONT_H) / 2, win->title,
            wTheme->title_fg, wTheme->title_bg, inner_w - win_h_pad * 2);
      }
      gfx_fillrect(win->x + win_border, body_top, inner_w, body_h, wTheme->bg);

      int max_content_h = 0;
      for (int i = 0; i < win->num_children; i++) {
        if (win->children[i]->y + win->children[i]->h > max_content_h)
          max_content_h = win->children[i]->y + win->children[i]->h;
      }
      int max_scroll = max_content_h - body_h;
      if (max_scroll < 0)
        max_scroll = 0;

      if (win->focused_idx >= 0 && win->focused_idx < win->num_children &&
          win->focused_idx != last_focused_idx) {
        GfxWidget *focused = win->children[win->focused_idx];
        int f_abs_y = body_top + focused->y - win->scroll_y;
        if (f_abs_y < body_top)
          win->scroll_y -= (body_top - f_abs_y);
        else if (f_abs_y + focused->h > body_top + body_h)
          win->scroll_y += (f_abs_y + focused->h - (body_top + body_h));
        last_focused_idx = win->focused_idx;
      }
      if (win->scroll_y > max_scroll)
        win->scroll_y = max_scroll;
      if (win->scroll_y < 0)
        win->scroll_y = 0;

      gfx_set_clip(win->x + win_border, body_top, inner_w, body_h);
      for (int i = 0; i < win->num_children; i++) {
        GfxWidget *child = win->children[i];
        int abs_x = win->x + win_border + child->x;
        int abs_y = body_top + child->y - win->scroll_y;
        if (abs_y + child->h < body_top || abs_y > body_top + body_h)
          continue;
        int is_focused = (i == win->focused_idx);
        if (child->draw)
          child->draw(win, child, abs_x, abs_y, is_focused);
      }
      gfx_clear_clip();

      if (max_content_h > body_h) {
        int sb_h = (body_h * body_h) / max_content_h;
        if (sb_h < 10)
          sb_h = 10;
        int sb_y = body_top + ((body_h - sb_h) * win->scroll_y) / max_scroll;
        gfx_fillrect(win->x + win->w - win_border - 4, body_top, 2, body_h,
                     wTheme->item_bg);
        gfx_fillrect(win->x + win->w - win_border - 4, sb_y, 2, sb_h,
                     wTheme->border_light);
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

    redraw = 1;
    int key_handled = 0;
    GfxWidget *focused = win->children[win->focused_idx];

    if (focused && focused->input) {
      int res = focused->input(win, focused, nav);
      if (res == 2)
        return win->focused_idx;
      if (res == 1)
        key_handled = 1;
    }

    if (!key_handled) {
      if (nav == NAV_DOWN || nav == NAV_TAB) {
        int n_idx = win->focused_idx, moved = 0;
        while (n_idx < win->num_children - 1) {
          n_idx++;
          if (win->children[n_idx]->focusable &&
              !win->children[n_idx]->disabled) {
            win->focused_idx = n_idx;
            moved = 1;
            break;
          }
        }
        if (!moved)
          win->scroll_y += 15;
      } else if (nav == NAV_UP) {
        int n_idx = win->focused_idx, moved = 0;
        while (n_idx > 0) {
          n_idx--;
          if (win->children[n_idx]->focusable &&
              !win->children[n_idx]->disabled) {
            win->focused_idx = n_idx;
            moved = 1;
            break;
          }
        }
        if (!moved)
          win->scroll_y -= 15;
      } else if (nav == NAV_LEFT) {
        int n_idx = win->focused_idx;
        while (n_idx > 0) {
          n_idx--;
          if (win->children[n_idx]->focusable &&
              !win->children[n_idx]->disabled) {
            if (abs(win->children[n_idx]->y - focused->y) < 10)
              win->focused_idx = n_idx;
            break;
          }
        }
      } else if (nav == NAV_RIGHT) {
        int n_idx = win->focused_idx;
        while (n_idx < win->num_children - 1) {
          n_idx++;
          if (win->children[n_idx]->focusable &&
              !win->children[n_idx]->disabled) {
            if (abs(win->children[n_idx]->y - focused->y) < 10)
              win->focused_idx = n_idx;
            break;
          }
        }
      } else if (nav == NAV_ESC) {
        while (any_key_pressed())
          msleep(20);
        return -1;
      }
    }
  }
}
