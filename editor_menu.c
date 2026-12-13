/*
 * editor_menu.c
 * The menu bar: built for the program's language each time it opens, drawn,
 * and turned into the same actions as the keys.  Part of the editor
 * (editor_int.h).
 */

#include <stdio.h>
#include <string.h>

#include <libndls.h>

#include "gfx.h"
#include "settings.h"
#include "editor_int.h"

static void menus_build(void);

/* ================================================================
 * Vertical popup menu
 * ================================================================ */

/* What a menu entry does: the ACT_ code of the key that does the same, or one
   of these for what has no key. */
#define MENU_SEPARATOR 0
#define MENU_LINE_ENDING (-100)
#define MENU_CLOSE (-101)
#define MENU_PREFERENCES (-102)
#define MENU_OPEN_AS (-103)

#define MENU_MAX 6
#define MENU_MAX_ITEMS 10

typedef struct {
  const char *label;
  const char *items[MENU_MAX_ITEMS];
  int cmds[MENU_MAX_ITEMS];
  int nitems;
} MenuDef;

/* Rebuilt each time the menu opens (menus_build): what it offers depends on
   the program's language. */
static MenuDef g_menus[MENU_MAX];
static int g_nmenus;


static MenuDef *menu_new(const char *label) {
  MenuDef *m = &g_menus[g_nmenus++];
  m->label = label;
  m->nitems = 0;
  return m;
}

static void menu_add(MenuDef *m, const char *item, int cmd) {
  if (m->nitems < MENU_MAX_ITEMS) {
    m->items[m->nitems] = item;
    m->cmds[m->nitems++] = cmd;
  }
}

/* The menus for the program as it is now: the editor's own entries, and
   those the language has something behind.  Entries are named after what the
   language calls them, with the editor's key for them. */
static void menus_build(void) {
  static char le_label[28], catalog2_label[48], help_label[48],
      build_label[64];

  g_nmenus = 0;

  MenuDef *m = menu_new("File");
  snprintf(le_label, sizeof(le_label), "Line Ending: %s",
           g_doc.crlf ? "CRLF" : "LF");
  menu_add(m, "Save (Ctrl+S)", ACT_SAVE);
  menu_add(m, "Save As (Ctrl+Shift+S)", ACT_SAVE_AS);
  menu_add(m, "Open (Ctrl+O)", ACT_OPEN);
  menu_add(m, "Open As...", MENU_OPEN_AS);
  menu_add(m, "---", MENU_SEPARATOR);
  menu_add(m, le_label, MENU_LINE_ENDING);
  menu_add(m, "---", MENU_SEPARATOR);
  menu_add(m, "Close", MENU_CLOSE);

  m = menu_new("Edit");
  menu_add(m, "Undo (Ctrl+Z)", ACT_UNDO);
  menu_add(m, "Redo (Ctrl+Y)", ACT_REDO);
  menu_add(m, "---", MENU_SEPARATOR);
  menu_add(m, "Cut (Ctrl+X)", ACT_CUT);
  menu_add(m, "Copy (Ctrl+C)", ACT_COPY);
  menu_add(m, "Paste (Ctrl+V)", ACT_PASTE);
  menu_add(m, "Select All (Ctrl+A)", ACT_SEL_ALL);
  menu_add(m, "---", MENU_SEPARATOR);
  menu_add(m, "Search (Ctrl+F)", ACT_SEARCH);
  menu_add(m, "Replace (Ctrl+H)", ACT_REPLACE);

  m = menu_new("Navigate");
  menu_add(m, "Go to Line (Ctrl+G)", ACT_GOTO_LINE);
  if (g_prog.lang->project)
    menu_add(m, "Go to Label (Ctrl+L)", ACT_GOTO_LABEL);
  menu_add(m, "File Top", ACT_FILE_TOP);
  menu_add(m, "File Bottom", ACT_FILE_BOT);

  if (g_prog.lang->ncatalogs > 0 || g_prog.lang->project || g_prog.lang->help) {
    m = menu_new("View");
    if (g_prog.lang->ncatalogs > 0)
      menu_add(m, g_prog.lang->catalogs[0].label, ACT_CATALOG);
    if (g_prog.lang->ncatalogs > 1) {
      snprintf(catalog2_label, sizeof(catalog2_label), "%s (Shift+Cat)",
               g_prog.lang->catalogs[1].label);
      menu_add(m, catalog2_label, ACT_CATALOG2);
    }
    if (g_prog.lang->project)
      menu_add(m, "Label Browser", ACT_GOTO_LABEL);
    if (g_prog.lang->help) {
      snprintf(help_label, sizeof(help_label), "%s (Ctrl+Trig)",
               g_prog.lang->help_label);
      menu_add(m, help_label, ACT_HELP);
    }
  }

  if (g_prog.lang->build) {
    /* Names what Ctrl+B builds when that is not the open file. */
    const char *verb = g_prog.lang->build->verb;
    const char *target = build_target();
    if (target[0] && !report_same_file(target, g_doc.path))
      snprintf(build_label, sizeof(build_label), "%s %.20s (Ctrl+B)", verb,
               report_base_name(target));
    else
      snprintf(build_label, sizeof(build_label), "%s (Ctrl+B)", verb);

    m = menu_new(verb);
    menu_add(m, build_label, ACT_BUILD);
  }

  m = menu_new("Settings");
  menu_add(m, "Preferences", MENU_PREFERENCES);
}

#define MENU_ROW_H 10
#define MENU_PAD_X 4
#define MENU_ORIGIN_X 0
#define MENU_ORIGIN_Y 0

static int menu_panel_w(int max_label_len) {
  return (max_label_len + 4) * GFX_CHAR_W;
}

static int menu_is_sep(const char *item) {
  return item[0] == '-' && item[1] == '-' && item[2] == '-';
}

static void menu_draw_panel(int px, int py, int pw, const char **items,
                            int nitems, int sel_row, int active) {
  int ph = nitems * MENU_ROW_H + 2;
  gfx_panel(px, py, pw, ph, 0); /* dropdown panel: no title bar */

  for (int i = 0; i < nitems; i++) {
    int ry = py + 1 + i * MENU_ROW_H;
    if (menu_is_sep(items[i])) {
      gfx_fillrect(px + 1, ry, pw - 2, MENU_ROW_H, g_default_theme.bg);
      int mid = ry + MENU_ROW_H / 2;
      gfx_hline(px + 2, mid, pw - 4, g_default_theme.border_light);
    } else if (i == sel_row) {
      uint16_t bg = active ? g_default_theme.accent : g_default_theme.item_bg;
      uint16_t fg = active ? g_default_theme.accent_text : g_default_theme.fg;
      gfx_fillrect(px + 1, ry, pw - 2, MENU_ROW_H, bg);
      gfx_drawstr(px + 1 + MENU_PAD_X, ry + 1, items[i], fg, bg);
    } else {
      gfx_fillrect(px + 1, ry, pw - 2, MENU_ROW_H, g_default_theme.bg);
      gfx_drawstr(px + 1 + MENU_PAD_X, ry + 1, items[i], g_default_theme.fg,
                  g_default_theme.bg);
    }
  }
}

static int menu_toplevel_w(void) {
  int maxlen = 0;
  for (int i = 0; i < g_nmenus; i++) {
    int l = (int)strlen(g_menus[i].label);
    if (l > maxlen)
      maxlen = l;
  }
  return menu_panel_w(maxlen);
}

static int menu_sub_w(int idx) {
  int maxlen = 0;
  for (int i = 0; i < g_menus[idx].nitems; i++) {
    int l = (int)strlen(g_menus[idx].items[i]);
    if (l > maxlen)
      maxlen = l;
  }
  return menu_panel_w(maxlen);
}

static void menu_draw(int top_sel, int sub_sel, int in_sub) {
  render_editor_core();

  int lw = menu_toplevel_w();

  const char *top_labels[MENU_MAX];
  for (int i = 0; i < g_nmenus; i++)
    top_labels[i] = g_menus[i].label;

  menu_draw_panel(MENU_ORIGIN_X, MENU_ORIGIN_Y, lw, top_labels, g_nmenus,
                  top_sel, !in_sub);

  {
    int ry = MENU_ORIGIN_Y + 1 + top_sel * MENU_ROW_H;
    uint16_t bg = !in_sub ? g_default_theme.accent : g_default_theme.item_bg;
    uint16_t fg = !in_sub ? g_default_theme.accent_text : g_default_theme.fg;
    gfx_drawchar(MENU_ORIGIN_X + lw - 2 - GFX_CHAR_W, ry + 1, '>', fg, bg);
  }

  int sw = menu_sub_w(top_sel);
  int sx = MENU_ORIGIN_X + lw;
  if (sx + sw > GFX_W)
    sx = MENU_ORIGIN_X - sw;
  int sy = MENU_ORIGIN_Y + top_sel * MENU_ROW_H;

  menu_draw_panel(sx, sy, sw, g_menus[top_sel].items, g_menus[top_sel].nitems,
                  in_sub ? sub_sel : -1, in_sub);

  gfx_flip();
}

/* The language may no longer be the one that claims the program's root:
   Preferences decide which names a language takes.  The program is then read
   again, from the open file - unless the user chose its language. */
static void language_recheck(void) {
  if (g_prog.chosen)
    return; /* the user's choice, not the name's */
  const char *root = project_root(&g_prog.project);
  if ((root ? lang_for_path(root) : lang_default()) == g_prog.lang)
    return;
  project_close(&g_prog.project);
  program_follow();
}

/* Do what the menu entry `sub` of menu `top` stands for.
   Returns 1 if handled (close menu + redraw), 2 if close editor requested.

   Cut, Paste and Replace unconditionally mutate the buffer and so require
   write permission up front.  Undo/Redo (no-ops when there is nothing to
   revert) and the reference windows (gated at the point of insertion) are
   deliberately not asked for it, mirroring act_needs_write for the keyboard
   path. */
static int menu_dispatch(int top, int sub) {
  int cmd = g_menus[top].cmds[sub];

  if ((cmd == ACT_CUT || cmd == ACT_PASTE || cmd == ACT_REPLACE) &&
      !editor_confirm_rw())
    return 1;

  switch (cmd) {
  case ACT_SAVE:
    editor_do_save();
    break;
  case ACT_SAVE_AS:
    editor_save_as();
    break;
  case ACT_OPEN:
    editor_open_file();
    break;
  case MENU_OPEN_AS:
    editor_open_as();
    break;
  case MENU_LINE_ENDING:
    g_doc.crlf = !g_doc.crlf;
    g_doc.modified = 1;
    break;
  case MENU_CLOSE:
    return 2;

  case ACT_UNDO:
    do_undo();
    break;
  case ACT_REDO:
    do_redo();
    break;
  case ACT_CUT:
    clipboard_copy(1);
    break;
  case ACT_COPY:
    clipboard_copy(0);
    break;
  case ACT_PASTE:
    clipboard_paste();
    break;
  case ACT_SEL_ALL:
    do_select_all();
    break;
  case ACT_SEARCH:
    editor_search();
    break;
  case ACT_REPLACE:
    editor_search_replace();
    break;

  case ACT_GOTO_LINE:
    editor_goto_line();
    break;
  case ACT_GOTO_LABEL:
    editor_label_browser();
    break;
  case ACT_FILE_TOP:
    do_file_top();
    break;
  case ACT_FILE_BOT:
    do_file_bot();
    break;

  case ACT_CATALOG:
    editor_catalog(0);
    break;
  case ACT_CATALOG2:
    editor_catalog(1);
    break;
  case ACT_HELP:
    editor_help();
    break;

  case ACT_BUILD:
    editor_build();
    break;

  case MENU_PREFERENCES:
    settings_ui_open();
    language_recheck();
    break;
  }

  return 1;
}

/* Returns 0 normally, 1 if editor should close (File > Close chosen) */
int menu_run(void) {
  int top_sel = 0;
  int sub_sel = 0;
  int in_sub = 0;
  int result = 0;

  menus_build();

  while (any_key_pressed())
    msleep(20);

  menu_draw(top_sel, sub_sel, in_sub);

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
      break;
    } else if (nav == NAV_UP) {
      if (in_sub) {
        int n = g_menus[top_sel].nitems;
        do {
          sub_sel = (sub_sel - 1 + n) % n;
        } while (menu_is_sep(g_menus[top_sel].items[sub_sel]));
      } else {
        top_sel = (top_sel - 1 + g_nmenus) % g_nmenus;
        sub_sel = 0;
      }
    } else if (nav == NAV_DOWN) {
      if (in_sub) {
        int n = g_menus[top_sel].nitems;
        do {
          sub_sel = (sub_sel + 1) % n;
        } while (menu_is_sep(g_menus[top_sel].items[sub_sel]));
      } else {
        top_sel = (top_sel + 1) % g_nmenus;
        sub_sel = 0;
      }
    } else if (nav == NAV_RIGHT) {
      if (!in_sub) {
        in_sub = 1;
        sub_sel = 0;
        while (menu_is_sep(g_menus[top_sel].items[sub_sel]) &&
               sub_sel < g_menus[top_sel].nitems - 1)
          sub_sel++;
      }
    } else if (nav == NAV_LEFT) {
      if (in_sub)
        in_sub = 0;
    } else if (nav == NAV_ENTER) {
      if (!in_sub) {
        in_sub = 1;
        sub_sel = 0;
        while (any_key_pressed())
          msleep(20);
      } else {
        while (any_key_pressed())
          msleep(20);
        int r = menu_dispatch(top_sel, sub_sel);
        if (r == 2) {
          result = 1;
          break;
        }
        if (r == 1)
          break;
      }
    }
    menu_draw(top_sel, sub_sel, in_sub);
  }

  render_all();
  return result;
}
