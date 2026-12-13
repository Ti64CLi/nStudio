/*
 * editor_search.c
 * Search, Replace and Go to Line.  Part of the editor (editor_int.h).
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libndls.h>

#include "gfx.h"
#include "editor_int.h"

/* ================================================================
 * Search / Search-and-Replace
 * ================================================================ */
#define SEARCH_MAX 128

static char g_search_pat[SEARCH_MAX] = "";
static char g_replace_str[SEARCH_MAX] = "";
static int g_search_case = 0; /* 0 = case-insensitive, 1 = case-sensitive */

/* Substring search in the logical buffer, honouring g_search_case.
   Returns logical position of match start, or -1. */
static int buf_find(int from, const char *pat, int patlen) {
  int buflen = gb_len(&g_doc.buf);
  if (patlen == 0)
    return -1;
  if (from < 0)
    from = 0;
  for (int i = from; i <= buflen - patlen; i++) {
    int ok = 1;
    for (int j = 0; j < patlen && ok; j++) {
      char a = gb_get(&g_doc.buf, i + j);
      char b = pat[j];
      if (g_search_case) {
        if (a != b)
          ok = 0;
      } else if (tolower((unsigned char)a) != tolower((unsigned char)b)) {
        ok = 0;
      }
    }
    if (ok)
      return i;
  }
  return -1;
}

/* Highlight the match [lo, hi) as the selection and scroll to it. */
static void search_select(int lo, int hi) {
  g_view.sel_anchor = lo;
  g_view.sel_active = hi;
  g_view.cursor_pos = hi;
  cursor_sync_pos();
  scroll_to_cursor();
}

/* Show a themed search-result status line briefly drawn over the editor.
   This is just a one-line overlay at the bottom; it disappears on next
   full render. */
static void search_draw_status(const char *msg) {
  int sy = GFX_H - STATUS_H;
  gfx_fillrect(0, sy, GFX_W, STATUS_H, g_default_theme.title_bg);
  gfx_drawstr_clipped(2, sy + 1, msg, g_default_theme.accent,
                      g_default_theme.title_bg, GFX_W - 4);
  gfx_flip();
}

static void search_status_hint(const char *action) {
  char msg[96];
  snprintf(msg, sizeof(msg), "%s   Tab:case[%s]  Esc:done", action,
           g_search_case ? "Aa" : "aa");
  search_draw_status(msg);
}

/* Interactive search loop.  Enter jumps to the next match (wrapping),
   Tab toggles case sensitivity, Esc ends.
   Returns 1 if something was found+selected, 0 if not found / cancelled. */
static int editor_search_loop(void) {
  int patlen = (int)strlen(g_search_pat);
  if (patlen == 0)
    return 0;

  int found = buf_find(g_view.cursor_pos + 1, g_search_pat, patlen);
  if (found < 0)
    found = buf_find(0, g_search_pat, patlen); /* wrap */
  if (found < 0) {
    search_draw_status("Not found.");
    msleep(800);
    return 0;
  }
  search_select(found, found + patlen);
  render_all();
  search_status_hint("Enter:next");

  while (any_key_pressed())
    msleep(20);
  for (;;) {
    while (!any_key_pressed()) {
      msleep(16);
      idle();
    }
    if (isKeyPressed(KEY_NSPIRE_ESC)) {
      while (any_key_pressed())
        msleep(20);
      sel_clear();
      break;
    }
    if (isKeyPressed(KEY_NSPIRE_TAB)) {
      while (any_key_pressed())
        msleep(20);
      g_search_case = !g_search_case;
      /* Re-anchor the search on the current match under the new mode. */
      int here = buf_find(g_view.cursor_pos - patlen, g_search_pat, patlen);
      if (here < 0)
        here = buf_find(0, g_search_pat, patlen);
      if (here >= 0) {
        search_select(here, here + patlen);
        render_all();
      }
      search_status_hint("Enter:next");
      continue;
    }
    if (isKeyPressed(KEY_NSPIRE_ENTER) || isKeyPressed(KEY_NSPIRE_CLICK)) {
      while (any_key_pressed())
        msleep(20);
      int next = buf_find(g_view.cursor_pos + 1, g_search_pat, patlen);
      if (next < 0)
        next = buf_find(0, g_search_pat, patlen);
      if (next < 0) {
        sel_clear();
        render_all();
        search_draw_status("No more matches.");
        msleep(600);
        break;
      }
      search_select(next, next + patlen);
      render_all();
      search_status_hint("Enter:next");
    } else {
      msleep(20);
    }
  }
  return 1;
}

void editor_search(void) {
  char tmp[SEARCH_MAX];
  strncpy(tmp, g_search_pat, SEARCH_MAX);
  tmp[SEARCH_MAX - 1] = '\0';
  if (!gfx_input_filename("Search", "Find:", tmp, SEARCH_MAX))
    return;
  strncpy(g_search_pat, tmp, SEARCH_MAX);
  g_search_pat[SEARCH_MAX - 1] = '\0';
  editor_search_loop();
}

/* Replace the patlen bytes at pos with g_replace_str.  Assumes the gap
   ops are done by the caller's snapshot policy.  Returns the number of
   replacement bytes actually written. */
/*
 * Replace `patlen` bytes at `pos` with `rep`, returning how many were written.
 *
 * The line table is deliberately NOT rebuilt here.  Nothing this function or
 * buf_find() does consults it - both work on raw buffer offsets - so a caller
 * replacing many matches can rebuild once at the end instead of once per
 * match, which is the difference between O(matches x file) and O(file).
 * Callers must rebuild before anything reads the table again, cursor_sync_pos()
 * and rendering included.
 */
static int do_one_replace(int pos, int patlen, const char *rep, int replen) {
  gb_move(&g_doc.buf, pos);
  for (int i = 0; i < patlen; i++)
    gb_delete(&g_doc.buf);
  int inserted = 0;
  for (int i = 0; i < replen; i++) {
    if (!gb_insert(&g_doc.buf, rep[i]))
      break;
    inserted++;
  }
  g_doc.modified = 1;
  return inserted;
}

/* Replace every match in the file as a single undo step. */
static int replace_all(int patlen, int replen) {
  undo_checkpoint(UK_OTHER);
  int from = 0, count = 0;
  for (;;) {
    int pos = buf_find(from, g_search_pat, patlen);
    if (pos < 0)
      break;
    int inserted = do_one_replace(pos, patlen, g_replace_str, replen);
    from = pos + inserted;
    count++;
    if (g_gb_oom)
      break;
  }
  rebuild_lines(&g_doc.buf); /* once for the whole run, not once per match */
  g_view.cursor_pos = 0;
  cursor_sync_pos();
  return count;
}

void editor_search_replace(void) {
  char tmp_pat[SEARCH_MAX], tmp_rep[SEARCH_MAX];
  strncpy(tmp_pat, g_search_pat, SEARCH_MAX);
  tmp_pat[SEARCH_MAX - 1] = '\0';
  strncpy(tmp_rep, g_replace_str, SEARCH_MAX);
  tmp_rep[SEARCH_MAX - 1] = '\0';
  if (!gfx_input_filename("Search", "Find:", tmp_pat, SEARCH_MAX))
    return;
  if (!gfx_input_filename("Replace", "Replace with:", tmp_rep, SEARCH_MAX))
    return;
  strncpy(g_search_pat, tmp_pat, SEARCH_MAX);
  g_search_pat[SEARCH_MAX - 1] = '\0';
  strncpy(g_replace_str, tmp_rep, SEARCH_MAX);
  g_replace_str[SEARCH_MAX - 1] = '\0';

  int patlen = (int)strlen(g_search_pat);
  int replen = (int)strlen(g_replace_str);
  if (patlen == 0)
    return;

  int replaced = 0;

  /* Interactive stepping from the cursor, wrapping once through the top. */
  int origin = g_view.cursor_pos;
  int wrapped = 0;
  int from = origin;

  while (any_key_pressed())
    msleep(20);

  for (;;) {
    int pos = buf_find(from, g_search_pat, patlen);
    if (pos < 0 || (wrapped && pos >= origin)) {
      if (!wrapped) {
        wrapped = 1;
        from = 0;
        continue;
      }
      break; /* whole file scanned */
    }

    search_select(pos, pos + patlen);
    scroll_to_cursor();
    render_all();
    search_status_hint("Enter:replace  Tab:skip  A:all");

    while (!any_key_pressed()) {
      msleep(16);
      idle();
    }

    if (isKeyPressed(KEY_NSPIRE_ESC)) {
      while (any_key_pressed())
        msleep(20);
      break;
    } else if (isKeyPressed(KEY_NSPIRE_A)) {
      while (any_key_pressed())
        msleep(20);
      replaced += replace_all(patlen, replen);
      break;
    } else if (isKeyPressed(KEY_NSPIRE_ENTER) ||
               isKeyPressed(KEY_NSPIRE_CLICK)) {
      while (any_key_pressed())
        msleep(20);
      undo_checkpoint(UK_OTHER);
      int inserted = do_one_replace(pos, patlen, g_replace_str, replen);
      rebuild_lines(&g_doc.buf);
      g_view.cursor_pos = pos + inserted;
      cursor_sync_pos();
      sel_clear();
      replaced++;
      /* A replacement shifts everything after pos by this delta. */
      int delta = inserted - patlen;
      if (wrapped)
        origin += delta;
      from = pos + inserted;
    } else if (isKeyPressed(KEY_NSPIRE_TAB)) {
      while (any_key_pressed())
        msleep(20);
      from = pos + patlen;
    } else {
      msleep(20);
      continue;
    }
    render_all();
  }

  sel_clear();
  render_all();
  char msg[48];
  snprintf(msg, sizeof(msg), "Replaced %d occurrence(s).", replaced);
  const char *body[1] = {msg};
  if (replaced > 0)
    gfx_window_alert("Replace Done", body, 1, "OK");
}

/* ================================================================
 * Goto Line
 * ================================================================ */
void editor_goto_line(void) {
  char buf[16];
  buf[0] = '\0';
  char prompt[48];
  snprintf(prompt, sizeof(prompt), "Line (1-%d):", num_lines);
  if (!gfx_input_filename("Go to Line", prompt, buf, sizeof(buf)))
    return;
  int ln = atoi(buf);
  if (ln < 1)
    ln = 1;
  if (ln > num_lines)
    ln = num_lines;
  jump_push();
  g_view.cursor_row = ln - 1;
  g_view.cursor_col = 0;
  cursor_sync_rowcol();
  scroll_to_cursor();
}
