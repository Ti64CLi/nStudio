/*
 * editor_edit.c
 * Changing the text: the cursor and how it moves, the selection, the
 * clipboard, undo and redo, every edit a key makes, and inserting what a
 * reference window returns.  Part of the editor (editor_int.h).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "settings.h"
#include "textdiff.h"
#include "undo.h"
#include "editor_int.h"

/* ================================================================
 * Cursor management
 * ================================================================ */

void cursor_sync_pos(void) {
  int i;
  int len = gb_len(&g_doc.buf);
  if (g_view.cursor_pos > len)
    g_view.cursor_pos = len;
  g_view.cursor_row = 0;
  for (i = 1; i < num_lines; i++) {
    if (line_starts[i] <= g_view.cursor_pos)
      g_view.cursor_row = i;
    else
      break;
  }
  g_view.cursor_col = g_view.cursor_pos - line_starts[g_view.cursor_row];
}

void cursor_sync_rowcol(void) {
  int ll = line_len(&g_doc.buf, g_view.cursor_row);
  if (g_view.cursor_col > ll)
    g_view.cursor_col = ll;
  g_view.cursor_pos = line_starts[g_view.cursor_row] + g_view.cursor_col;
}

void scroll_to_cursor(void) {
  if (g_view.cursor_row < g_view.scroll_row)
    g_view.scroll_row = g_view.cursor_row;
  if (g_view.cursor_row >= g_view.scroll_row + ROWS_VIS)
    g_view.scroll_row = g_view.cursor_row - ROWS_VIS + 1;
  if (g_view.cursor_col < g_view.scroll_col)
    g_view.scroll_col = g_view.cursor_col;
  if (g_view.cursor_col >= g_view.scroll_col + COLS_VIS)
    g_view.scroll_col = g_view.cursor_col - COLS_VIS + 1;
}

/* Ask before the first modification of a read-only file.
   Returns 1 if editing may proceed. */
int editor_confirm_rw(void) {
  if (!g_doc.readonly)
    return 1;
  static const char *body[] = {
      "This file was opened read-only because it",
      "holds binary data, which editing as text",
      "may corrupt.  Enable editing anyway?"};
  if (gfx_window_confirm2("Read-only", body, 3, "Enable editing", "Cancel") ==
      0) {
    g_doc.readonly = 0;
    return 1;
  }
  return 0;
}

/* ================================================================
 * The text of one line
 * ================================================================ */
/* Scratch text for the current line.  Common lines use a fixed fast-path
   buffer; unusually long lines spill into a dynamic buffer grown on demand
   (up to LINE_SCRATCH_MAX), so the editor is not tied to a fixed line length.
   line_scratch always points at whichever buffer holds the current line and
   is never NULL.  line_dyn is retained across lines and files as a cache -
   it is only ever allocated when a genuinely long line is encountered. */
#define LINE_SCRATCH_STATIC 1024
#define LINE_SCRATCH_MAX 65536 /* safety bound, far beyond any real line */

static char line_static[LINE_SCRATCH_STATIC];
static char *line_dyn = NULL;
static int line_dyn_cap = 0;
char *line_scratch = line_static;

/* Point line_scratch at a buffer sized for a line of `need` chars and return
   the greatest length it can hold.  Normally that is `need`; it is clamped
   only when an allocation fails or the safety bound is hit, so an over-long
   or pathological line degrades gracefully instead of over-allocating. */
static int line_scratch_reserve(int need) {
  if (need > LINE_SCRATCH_MAX)
    need = LINE_SCRATCH_MAX; /* the most we will ever hold */
  if (need < LINE_SCRATCH_STATIC) {
    line_scratch = line_static;
    return LINE_SCRATCH_STATIC - 1;
  }
  /* need is now in [LINE_SCRATCH_STATIC, LINE_SCRATCH_MAX]; grow the dynamic
     buffer to hold need+1 bytes, never past the safety ceiling. */
  if (need + 1 > line_dyn_cap) {
    int newcap = line_dyn_cap ? line_dyn_cap : LINE_SCRATCH_STATIC;
    while (newcap < need + 1)
      newcap *= 2;
    if (newcap > LINE_SCRATCH_MAX + 1)
      newcap = LINE_SCRATCH_MAX + 1;
    char *nb = (char *)realloc(line_dyn, (size_t)newcap);
    if (!nb) {
      line_scratch = line_static; /* grow failed: clamp to the static buffer */
      return LINE_SCRATCH_STATIC - 1;
    }
    line_dyn = nb;
    line_dyn_cap = newcap;
  }
  line_scratch = line_dyn;
  /* Never report more than `need` (the clamped line length) or the buffer. */
  return (need < line_dyn_cap) ? need : line_dyn_cap - 1;
}

void extract_line(int row) {
  int start = line_starts[row];
  int ll = line_len(&g_doc.buf, row);
  int maxll = line_scratch_reserve(ll);
  if (ll > maxll)
    ll = maxll;

  /* Copy directly from the gap buffer's two contiguous halves. */
  int out = 0;
  if (start < g_doc.buf.gap_lo) {
    int take = g_doc.buf.gap_lo - start;
    if (take > ll)
      take = ll;
    memcpy(line_scratch, g_doc.buf.buf + start, take);
    out += take;
  }
  if (out < ll) {
    int phys_start = (start < g_doc.buf.gap_lo)
                         ? g_doc.buf.gap_hi
                         : g_doc.buf.gap_hi + (start - g_doc.buf.gap_lo);
    memcpy(line_scratch + out, g_doc.buf.buf + phys_start, ll - out);
  }
  line_scratch[ll] = '\0';
}

/* ================================================================
 * Selection
 *
 * A selection is active when g_view.sel_anchor != g_view.sel_active.
 * Both are logical positions in the gap buffer.
 * g_view.sel_anchor is where the selection started (fixed end).
 * g_view.sel_active follows the cursor (moving end).
 * ================================================================ */

int sel_lo(void) {
  if (g_view.sel_anchor == SEL_NONE)
    return g_view.cursor_pos;
  return g_view.sel_anchor < g_view.sel_active ? g_view.sel_anchor
                                               : g_view.sel_active;
}
int sel_hi(void) {
  if (g_view.sel_anchor == SEL_NONE)
    return g_view.cursor_pos;
  return g_view.sel_anchor < g_view.sel_active ? g_view.sel_active
                                               : g_view.sel_anchor;
}
int sel_active_flag(void) {
  return g_view.sel_anchor != SEL_NONE &&
         g_view.sel_anchor != g_view.sel_active;
}

void sel_clear(void) {
  g_view.sel_anchor = SEL_NONE;
  g_view.sel_active = 0;
}

/* Start or extend a selection. Call AFTER moving g_view.cursor_pos. */
static void sel_extend(int old_pos) {
  if (g_view.sel_anchor == SEL_NONE)
    g_view.sel_anchor = old_pos; /* fix the anchor where we started */
  g_view.sel_active = g_view.cursor_pos;
}

/* Delete the selected region, leave cursor at sel_lo. */
static void sel_delete_region(void) {
  if (!sel_active_flag())
    return;
  int lo = sel_lo(), hi = sel_hi();
  gb_move(&g_doc.buf, lo);
  for (int i = 0; i < hi - lo; i++)
    gb_delete(&g_doc.buf);
  g_view.cursor_pos = lo;
  rebuild_lines(&g_doc.buf);
  cursor_sync_pos();
  g_doc.modified = 1;
  sel_clear();
}

/* ================================================================
 * Clipboard
 * ================================================================ */
static char *g_clipboard = NULL;
static int g_clipboard_len = 0;

void clipboard_copy(int cut) {
  if (!sel_active_flag())
    return;
  int lo = sel_lo(), hi = sel_hi(), len = hi - lo;
  free(g_clipboard);
  g_clipboard = (char *)malloc(len + 1);
  if (!g_clipboard) {
    g_clipboard_len = 0;
    return;
  }
  for (int i = 0; i < len; i++)
    g_clipboard[i] = gb_get(&g_doc.buf, lo + i);
  g_clipboard[len] = '\0';
  g_clipboard_len = len;
  if (cut) {
    undo_checkpoint(UK_OTHER);
    sel_delete_region();
  } else {
    sel_clear();
  }
}

void clipboard_paste(void) {
  if (!g_clipboard || g_clipboard_len == 0)
    return;
  undo_checkpoint(UK_OTHER);
  if (sel_active_flag())
    sel_delete_region();
  gb_move(&g_doc.buf, g_view.cursor_pos);
  for (int i = 0; i < g_clipboard_len; i++) {
    if (!gb_insert(&g_doc.buf, g_clipboard[i]))
      break;
    g_view.cursor_pos++;
  }
  rebuild_lines(&g_doc.buf);
  cursor_sync_pos();
  g_doc.modified = 1;
}

/* ================================================================
 * Undo / Redo
 *
 * The history (undo.c) stores only the region each edit changed, so its
 * cost follows how much was edited rather than how large the file is - a
 * ring of whole-buffer copies would need more memory than the calculator
 * has on a large source, and undo would quietly stop working there.
 *
 * Deriving a delta needs the text from both before and after an edit, but
 * undo_checkpoint() runs before the mutation, so recording lags by one
 * step: g_last holds the text as of the last checkpoint, and the next
 * flush diffs it against the buffer.  Coalescing then costs nothing - a
 * run of same-kind edits simply does not flush, so the whole run is
 * recorded as the single entry it should be.
 * ================================================================ */

/*
 * Text as of the last checkpoint, with the editor state from that moment.
 *
 * The buffer is kept across flushes and grown as needed rather than
 * reallocated each time, and it is patched with the change just recorded
 * instead of being re-copied from the file.  Recording an edit therefore costs
 * two scans and one memmove rather than two allocations and two full copies of
 * the file, without a second file-sized buffer resident to pay for it.
 */
static char *g_last;
static int g_last_len;
static int g_last_cap;
static int g_last_cursor, g_last_anchor, g_last_active;

static void undo_note_state(void) {
  g_last_cursor = g_view.cursor_pos;
  g_last_anchor = g_view.sel_anchor;
  g_last_active = g_view.sel_active;
}

/* Make room for `need` bytes plus a terminator.  The existing contents and
   capacity survive a failure. */
static int last_reserve(int need) {
  if (need + 1 <= g_last_cap)
    return 1;
  int cap = g_last_cap ? g_last_cap : 1024;
  while (cap < need + 1) {
    if (cap > 0x3fffffff)
      return 0;
    cap *= 2;
  }
  char *nb = (char *)realloc(g_last, (size_t)cap);
  if (!nb)
    return 0;
  g_last = nb;
  g_last_cap = cap;
  return 1;
}

/* Adopt the current buffer as the reference for the next delta.  Returns 0 if
   the snapshot could not be taken, in which case g_last still describes an
   older state and the history no longer lines up with the buffer. */
static int undo_mark(void) {
  int len = gb_len(&g_doc.buf);
  if (!last_reserve(len))
    return 0;
  /* The gap buffer is two contiguous runs: copy them, not byte by byte. */
  memcpy(g_last, g_doc.buf.buf, (size_t)g_doc.buf.gap_lo);
  int after = g_doc.buf.size - g_doc.buf.gap_hi;
  memcpy(g_last + g_doc.buf.gap_lo, g_doc.buf.buf + g_doc.buf.gap_hi,
         (size_t)after);
  g_last[len] = '\0';
  g_last_len = len;
  undo_note_state();
  return 1;
}

/* Apply the change just recorded to g_last, so it tracks the buffer without
   being copied from it again. */
static int last_patch(int pos, int old_len, const char *new_text, int new_len) {
  int newlen = g_last_len - old_len + new_len;
  if (!last_reserve(newlen))
    return 0;
  memmove(g_last + pos + new_len, g_last + pos + old_len,
          (size_t)(g_last_len - pos - old_len));
  if (new_len > 0)
    memcpy(g_last + pos, new_text, (size_t)new_len);
  g_last_len = newlen;
  g_last[newlen] = '\0';
  undo_note_state();
  return 1;
}

/*
 * Record whatever has changed since the last mark as one history entry.
 *
 * Returns 1 while the history still describes the buffer, and 0 once it does
 * not - the buffer changed but the change could not be stored.  That case must
 * not be ignored: applying an older entry afterwards would delete bytes at a
 * position derived from text the buffer no longer holds, corrupting it.
 */
static int undo_flush(void) {
  if (!g_last)
    return 1; /* no reference yet, so nothing can be out of step */

  /* Compare against the live buffer: no copy of the file is made, and only the
     span that actually changed is ever handled. */
  int pos, old_len, new_len;
  buf_diff_span_gap(g_last, g_last_len, &g_doc.buf, &pos, &old_len, &new_len);
  if (old_len == 0 && new_len == 0) {
    undo_note_state(); /* unchanged text, but the cursor may have moved */
    return 1;
  }

  char *nb = NULL;
  if (new_len > 0) {
    nb = (char *)malloc((size_t)new_len);
    if (!nb)
      return 0;
    for (int i = 0; i < new_len; i++)
      nb[i] = gb_get(&g_doc.buf, pos + i);
  }

  int rec = undo_record_span(pos, g_last + pos, old_len, nb, new_len,
                             g_last_cursor, g_last_anchor, g_last_active,
                             g_view.cursor_pos, g_view.sel_anchor,
                             g_view.sel_active);
  int ok = (rec >= 0) && last_patch(pos, old_len, nb, new_len);
  free(nb);
  return ok;
}


/* Called when the history can no longer be trusted.  Dropping it costs the
   user their undo depth; keeping it risks patching the buffer from entries
   that describe text it no longer holds, which costs them their work. */
static void undo_history_lost(void) {
  undo_forget();
  snprintf(g_status.text, sizeof(g_status.text),
           " Out of memory: undo history cleared");
}

/* Drop the history entirely (a new file, or leaving the editor). */
void undo_forget(void) {
  undo_reset();
  free(g_last);
  g_last = NULL;
  g_last_len = 0;
  g_last_cap = 0;
}

/* Undo coalescing: consecutive same-kind edits share one entry, so undo
   steps back a word or an edit at a time rather than a keystroke.
   Movement and other operations break the group. */
static UndoKind g_undo_kind = UK_NONE;

/* Force the next edit to start a fresh undo group. */
void undo_break(void) { g_undo_kind = UK_NONE; }

/* Put the buffer back the way `d` describes and restore the editor state
   that went with it.  `remove`/`insert` pick the direction. */
static void undo_apply(int pos, int remove_len, const char *insert,
                       int insert_len, int cursor, int anchor, int active) {
  gb_move(&g_doc.buf, pos);
  for (int i = 0; i < remove_len; i++)
    gb_delete(&g_doc.buf);
  if (insert_len > 0)
    gb_insert_n(&g_doc.buf, insert, insert_len);
  rebuild_lines(&g_doc.buf);

  g_view.cursor_pos = cursor;
  if (g_view.cursor_pos > gb_len(&g_doc.buf))
    g_view.cursor_pos = gb_len(&g_doc.buf);
  if (g_view.cursor_pos < 0)
    g_view.cursor_pos = 0;
  g_view.sel_anchor = anchor;
  g_view.sel_active = active;
  cursor_sync_pos();
  g_doc.modified = 1;
  diag_file_edited(); /* the buffer moved; drop this file's diagnostics */
  if (g_prog.root_is_built)
    g_prog.build_stale = 1;

  /* The buffer is now the reference for the next delta.  If that cannot be
     captured, g_last still describes the pre-undo text and the next flush would
     record the undo itself as an edit, so drop the history instead. */
  if (!undo_mark())
    undo_history_lost();
}

void do_undo(void) {
  /* Fold in an edit still in progress.  If it could not be recorded the
     history no longer matches the buffer, so there is nothing safe to apply. */
  if (!undo_flush()) {
    undo_history_lost();
    return;
  }
  const UndoDelta *d = undo_take_undo();
  if (!d)
    return;
  undo_apply(d->pos, d->new_len, d->old_text, d->old_len, d->cursor_before,
             d->anchor_before, d->active_before);
  undo_break();
}

void do_redo(void) {
  /* Fold in an edit still in progress first.  If there is one, recording it
     discards the redo path - editing after an undo has always done that - and
     the take below correctly finds nothing.  Skipping this would apply a delta
     describing a state the buffer no longer holds, corrupting the text - and so
     would carrying on after a flush that failed. */
  if (!undo_flush()) {
    undo_history_lost();
    return;
  }
  const UndoDelta *d = undo_take_redo();
  if (!d)
    return;
  undo_apply(d->pos, d->old_len, d->new_text, d->new_len, d->cursor_after,
             d->anchor_after, d->active_after);
  undo_break();
}

/* Called before a mutation.  Runs of the same kind coalesce into one entry;
   everything else closes the previous entry first. */
void undo_checkpoint(UndoKind kind) {
  diag_file_edited(); /* an edit invalidates this file's diagnostics */
  if (g_prog.root_is_built)
    /* ...and leaves the built program behind the source */
    g_prog.build_stale = 1;
  int coalesce =
      (kind == g_undo_kind) && (kind == UK_INSERT || kind == UK_DELETE);
  if (!coalesce) {
    if (g_last) {
      if (!undo_flush())
        undo_history_lost();
    } else if (!undo_mark()) {
      /* First edit of the session and no reference could be taken; without one
         nothing is recorded, so say so rather than fail silently. */
      undo_history_lost();
    }
  }
  g_undo_kind = kind;
}

/* ================================================================
 * Editor actions
 * ================================================================ */

/* ================================================================
 * Automatic bracket completion
 *
 * Applies only to brackets typed directly on the keyboard (routed through
 * editor_type_char).  Programmatic insertion via the catalog, syscall and
 * character-map pickers still goes straight through do_insert_char, so it
 * is never auto-completed.
 * ================================================================ */
static char bracket_close_for(char open) {
  switch (open) {
  case '(':
    return ')';
  case '[':
    return ']';
  case '{':
    return '}';
  default:
    return 0;
  }
}

static int is_close_bracket(char c) {
  return c == ')' || c == ']' || c == '}';
}

/* True when (open, close) form an empty pair the cursor sits between. */
static int is_auto_pair(char open, char close) {
  return close != 0 && bracket_close_for(open) == close;
}

/* Auto-close an opener only when the character it would sit in front of is
   a natural boundary, so typing "(" before a word does not wedge a ")" into
   the middle of it. */
static int autopair_context_ok(void) {
  int len = gb_len(&g_doc.buf);
  if (g_view.cursor_pos >= len)
    return 1; /* end of line / buffer */
  char n = gb_get(&g_doc.buf, g_view.cursor_pos);
  return n == ' ' || n == '\t' || n == '\n' || n == '\r' ||
         is_close_bracket(n) || n == ',' || n == ';';
}

/* Insert an "open close" pair and leave the cursor between them, as a
   single undo step. */
static void insert_pair(char open, char close) {
  undo_checkpoint(UK_OTHER);
  int pos = g_view.cursor_pos;
  int before = gb_len(&g_doc.buf);
  gb_move(&g_doc.buf, g_view.cursor_pos);
  if (gb_insert(&g_doc.buf, open)) {
    g_view.cursor_pos++;
    gb_move(&g_doc.buf, g_view.cursor_pos);
    gb_insert(&g_doc.buf, close); /* cursor stays in front of the closer */
  }
  /* Brackets only: no line break, so the table just slides. */
  lines_shift(pos, gb_len(&g_doc.buf) - before);
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_insert_char(char c) {
  int wordy = lang_is_word_char(g_prog.lang, c);
  undo_checkpoint(UK_INSERT);
  if (sel_active_flag())
    sel_delete_region();

  int pos = g_view.cursor_pos;
  int before = gb_len(&g_doc.buf);
  gb_move(&g_doc.buf, g_view.cursor_pos);
  if (gb_insert(&g_doc.buf, c))
    g_view.cursor_pos++;
  if (c == '\n')
    rebuild_lines(&g_doc.buf); /* a new line: the table's shape changes */
  else
    lines_shift(pos, gb_len(&g_doc.buf) - before);
  cursor_sync_pos();
  g_doc.modified = 1;
  if (!wordy)
    undo_break(); /* whitespace / punctuation ends the typing group */
}

/* Handle a directly typed printable character: apply bracket auto-completion
   where it feels natural, otherwise fall back to a plain insert.  Only
   keyboard typing routes through here. */
void editor_type_char(char c) {
  /* Typing a closer where the same closer already sits: step over it rather
     than doubling it (makes auto-closed pairs painless to finish). */
  if (is_close_bracket(c) && !sel_active_flag() &&
      g_view.cursor_pos < gb_len(&g_doc.buf) &&
      gb_get(&g_doc.buf, g_view.cursor_pos) == c) {
    g_view.cursor_pos++;
    cursor_sync_pos();
    undo_break(); /* a cursor move ends the current typing group */
    return;
  }

  /* Auto-close an opener in a safe context.  Never while a selection is
     active, so the existing type-over-selection behaviour is preserved. */
  char close = bracket_close_for(c);
  if (close && !sel_active_flag() && autopair_context_ok()) {
    insert_pair(c, close);
    return;
  }

  do_insert_char(c);
}

void do_enter(void) {
  undo_checkpoint(UK_OTHER);
  if (sel_active_flag())
    sel_delete_region();

  int indent = 0;
  int line_start = line_starts[g_view.cursor_row];
  int ll = line_len(&g_doc.buf, g_view.cursor_row);

  /* Only look for indentation spaces that are BEFORE the cursor */
  int max_indent = g_view.cursor_pos - line_start;

  if (g_settings.auto_indent) {
    while (indent < ll && indent < max_indent) {
      char c = gb_get(&g_doc.buf, line_start + indent);
      if (c == ' ' || c == '\t')
        indent++;
      else
        break;
    }
  }

  gb_move(&g_doc.buf, g_view.cursor_pos);
  if (gb_insert(&g_doc.buf, '\n'))
    g_view.cursor_pos++;

  int i;
  for (i = 0; i < indent; i++) {
    /* Safe to read from line_start + i because it is strictly before the
     * insertion point */
    if (!gb_insert(&g_doc.buf, gb_get(&g_doc.buf, line_start + i)))
      break;
    g_view.cursor_pos++;
  }

  rebuild_lines(&g_doc.buf);
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_backspace(void) {
  if (sel_active_flag()) {
    undo_checkpoint(UK_OTHER);
    sel_delete_region();
    return;
  }
  if (g_view.cursor_pos == 0)
    return;

  /* Backspacing the opener of an empty auto-pair removes the closer too. */
  if (g_view.cursor_pos < gb_len(&g_doc.buf) &&
      is_auto_pair(gb_get(&g_doc.buf, g_view.cursor_pos - 1),
                   gb_get(&g_doc.buf, g_view.cursor_pos))) {
    undo_checkpoint(UK_OTHER);
    gb_move(&g_doc.buf, g_view.cursor_pos);
    gb_delete(&g_doc.buf);    /* the closer, at the cursor */
    gb_backspace(&g_doc.buf); /* the opener, before the cursor */
    g_view.cursor_pos--;
    /* both are brackets, never a line break */
    lines_shift(g_view.cursor_pos, -2);
    cursor_sync_pos();
    g_doc.modified = 1;
    return;
  }

  undo_checkpoint(UK_DELETE);
  int erased_nl = (gb_get(&g_doc.buf, g_view.cursor_pos - 1) == '\n');
  gb_move(&g_doc.buf, g_view.cursor_pos);
  gb_backspace(&g_doc.buf);
  g_view.cursor_pos--;
  if (erased_nl)
    rebuild_lines(&g_doc.buf); /* two lines join: the table loses an entry */
  else
    lines_shift(g_view.cursor_pos, -1);
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_delete(void) {
  if (sel_active_flag()) {
    undo_checkpoint(UK_OTHER);
    sel_delete_region();
    return;
  }
  if (g_view.cursor_pos >= gb_len(&g_doc.buf))
    return;
  undo_checkpoint(UK_DELETE);
  int erased_nl = (gb_get(&g_doc.buf, g_view.cursor_pos) == '\n');
  gb_move(&g_doc.buf, g_view.cursor_pos);
  gb_delete(&g_doc.buf);
  if (erased_nl)
    rebuild_lines(&g_doc.buf); /* two lines join: the table loses an entry */
  else
    lines_shift(g_view.cursor_pos, -1);
  cursor_sync_pos();
  g_doc.modified = 1;
}

/* Indent (outdent=0) or outdent (outdent=1) every line touched by the
   current selection by one tab width, keeping the whole block selected. */
static void indent_selection(int outdent) {
  int tw = g_settings.tab_width;
  int lo = sel_lo(), hi = sel_hi();

  int r0 = 0, r1 = 0;
  for (int r = 0; r < num_lines; r++) {
    if (line_starts[r] <= lo)
      r0 = r;
    if (line_starts[r] <= hi)
      r1 = r;
  }
  /* If the selection ends exactly at a line start, that trailing line is
     not really included. */
  if (r1 > r0 && line_starts[r1] == hi)
    r1--;

  undo_checkpoint(UK_OTHER);
  for (int r = r0; r <= r1; r++) {
    int start = line_starts[r];
    if (outdent) {
      int ll = line_len(&g_doc.buf, r);
      int rem = 0;
      if (ll > 0 && gb_get(&g_doc.buf, start) == '\t') {
        rem = 1;
      } else {
        while (rem < tw && rem < ll && gb_get(&g_doc.buf, start + rem) == ' ')
          rem++;
      }
      if (rem > 0) {
        gb_move(&g_doc.buf, start);
        for (int i = 0; i < rem; i++)
          gb_delete(&g_doc.buf);
      }
    } else {
      gb_move(&g_doc.buf, start);
      for (int i = 0; i < tw; i++)
        gb_insert(&g_doc.buf, ' ');
    }
    rebuild_lines(&g_doc.buf);
  }

  /* Re-select the whole affected block. */
  g_view.sel_anchor = line_starts[r0];
  g_view.sel_active = line_starts[r1] + line_len(&g_doc.buf, r1);
  g_view.cursor_pos = g_view.sel_active;
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_tab(void) {
  if (sel_active_flag()) {
    indent_selection(0);
    return;
  }
  undo_checkpoint(UK_OTHER);
  /* Align to the next tab stop rather than always inserting tab_width. */
  int tw = g_settings.tab_width;
  int n = tw - (g_view.cursor_col % tw);
  if (n <= 0)
    n = tw;
  int pos = g_view.cursor_pos;
  int before = gb_len(&g_doc.buf);
  gb_move(&g_doc.buf, g_view.cursor_pos);
  for (int i = 0; i < n; i++) {
    if (!gb_insert(&g_doc.buf, ' '))
      break;
    g_view.cursor_pos++;
  }
  /* Spaces only: the table just slides. */
  lines_shift(pos, gb_len(&g_doc.buf) - before);
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_untab(void) {
  if (sel_active_flag()) {
    indent_selection(1);
    return;
  }
  /* Outdent the current line. */
  undo_checkpoint(UK_OTHER);
  int tw = g_settings.tab_width;
  int start = line_starts[g_view.cursor_row];
  int ll = line_len(&g_doc.buf, g_view.cursor_row);
  int rem = 0;
  if (ll > 0 && gb_get(&g_doc.buf, start) == '\t') {
    rem = 1;
  } else {
    while (rem < tw && rem < ll && gb_get(&g_doc.buf, start + rem) == ' ')
      rem++;
  }
  if (rem > 0) {
    gb_move(&g_doc.buf, start);
    for (int i = 0; i < rem; i++)
      gb_delete(&g_doc.buf);
    /* Leading whitespace only, so no line break is removed.  `start` is this
       line's own start, which stays put; later lines slide back. */
    lines_shift(start, -rem);
    if (g_view.cursor_col >= rem)
      g_view.cursor_col -= rem;
    else
      g_view.cursor_col = 0;
    cursor_sync_rowcol();
    g_doc.modified = 1;
  }
}

void do_left(void) {
  if (sel_active_flag()) {
    g_view.cursor_pos = sel_lo();
    sel_clear();
    cursor_sync_pos();
    return;
  }
  if (g_view.cursor_pos > 0) {
    g_view.cursor_pos--;
    cursor_sync_pos();
  }
}

void do_right(void) {
  if (sel_active_flag()) {
    g_view.cursor_pos = sel_hi();
    sel_clear();
    cursor_sync_pos();
    return;
  }
  if (g_view.cursor_pos < gb_len(&g_doc.buf)) {
    g_view.cursor_pos++;
    cursor_sync_pos();
  }
}

void do_up(void) {
  /* Collapse a selection to its top edge first, like Left does. */
  if (sel_active_flag()) {
    g_view.cursor_pos = sel_lo();
    sel_clear();
    cursor_sync_pos();
    g_view.goal_col = g_view.cursor_col;
    return;
  }
  if (g_view.cursor_row > 0) {
    g_view.cursor_row--;
    g_view.cursor_col = g_view.goal_col;
    cursor_sync_rowcol();
  }
}

void do_down(void) {
  /* Collapse a selection to its bottom edge first, like Right does. */
  if (sel_active_flag()) {
    g_view.cursor_pos = sel_hi();
    sel_clear();
    cursor_sync_pos();
    g_view.goal_col = g_view.cursor_col;
    return;
  }
  if (g_view.cursor_row < num_lines - 1) {
    g_view.cursor_row++;
    g_view.cursor_col = g_view.goal_col;
    cursor_sync_rowcol();
  }
}

void do_home(void) {
  sel_clear();
  g_view.cursor_col = 0;
  cursor_sync_rowcol();
}

void do_end(void) {
  sel_clear();
  g_view.cursor_col = line_len(&g_doc.buf, g_view.cursor_row);
  cursor_sync_rowcol();
}

void do_pgup(void) {
  sel_clear();
  g_view.cursor_row -= ROWS_VIS;
  if (g_view.cursor_row < 0)
    g_view.cursor_row = 0;
  g_view.cursor_col = g_view.goal_col;
  cursor_sync_rowcol();
}

void do_pgdn(void) {
  sel_clear();
  g_view.cursor_row += ROWS_VIS;
  if (g_view.cursor_row >= num_lines)
    g_view.cursor_row = num_lines - 1;
  g_view.cursor_col = g_view.goal_col;
  cursor_sync_rowcol();
}

/* A word is what the language says it is made of. */
#define IS_WORD(c) lang_is_word_char(g_prog.lang, (c))
#define IS_HSPACE(c) ((c) == ' ' || (c) == '\t')

void do_word_left(void) {
  sel_clear();
  if (g_view.cursor_pos == 0)
    return;
  while (g_view.cursor_pos > 0 &&
         IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos - 1)))
    g_view.cursor_pos--;
  if (g_view.cursor_pos == 0) {
    cursor_sync_pos();
    return;
  }
  if (IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos - 1))) {
    while (g_view.cursor_pos > 0 &&
           IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos - 1)))
      g_view.cursor_pos--;
  } else {
    g_view.cursor_pos--;
  }
  cursor_sync_pos();
}

void do_word_right(void) {
  sel_clear();
  int len = gb_len(&g_doc.buf);
  if (g_view.cursor_pos >= len)
    return;
  if (IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos))) {
    while (g_view.cursor_pos < len &&
           IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos)))
      g_view.cursor_pos++;
  } else if (!IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos))) {
    g_view.cursor_pos++;
  }
  while (g_view.cursor_pos < len &&
         IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos)))
    g_view.cursor_pos++;
  cursor_sync_pos();
}

void do_bs_word(void) {
  if (sel_active_flag()) {
    undo_checkpoint(UK_OTHER);
    sel_delete_region();
    return;
  }
  if (g_view.cursor_pos == 0)
    return;
  undo_checkpoint(UK_OTHER);
  int old_pos = g_view.cursor_pos;

  /* Find the start of the previous word */
  while (g_view.cursor_pos > 0 &&
         IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos - 1)))
    g_view.cursor_pos--;
  if (g_view.cursor_pos > 0) {
    if (IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos - 1))) {
      while (g_view.cursor_pos > 0 &&
             IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos - 1)))
        g_view.cursor_pos--;
    } else {
      g_view.cursor_pos--;
    }
  }

  int count = old_pos - g_view.cursor_pos;
  g_view.cursor_pos = old_pos; /* Restore cursor to delete backwards */
  gb_move(&g_doc.buf, g_view.cursor_pos);
  for (int i = 0; i < count; i++) {
    gb_backspace(&g_doc.buf);
    g_view.cursor_pos--;
  }
  rebuild_lines(&g_doc.buf);
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_del_word(void) {
  if (sel_active_flag()) {
    undo_checkpoint(UK_OTHER);
    sel_delete_region();
    return;
  }
  int len = gb_len(&g_doc.buf);
  if (g_view.cursor_pos >= len)
    return;
  undo_checkpoint(UK_OTHER);
  int target_pos = g_view.cursor_pos;

  /* Find the end of the next word */
  if (IS_WORD(gb_get(&g_doc.buf, target_pos))) {
    while (target_pos < len && IS_WORD(gb_get(&g_doc.buf, target_pos)))
      target_pos++;
  } else if (!IS_HSPACE(gb_get(&g_doc.buf, target_pos))) {
    target_pos++;
  }
  while (target_pos < len && IS_HSPACE(gb_get(&g_doc.buf, target_pos)))
    target_pos++;

  int count = target_pos - g_view.cursor_pos;
  gb_move(&g_doc.buf, g_view.cursor_pos);
  for (int i = 0; i < count; i++) {
    gb_delete(&g_doc.buf);
  }
  rebuild_lines(&g_doc.buf);
  cursor_sync_pos();
  g_doc.modified = 1;
}

void do_file_top(void) {
  sel_clear();
  g_view.cursor_pos = 0;
  g_view.cursor_row = 0;
  g_view.cursor_col = 0;
  g_view.scroll_row = 0;
  g_view.scroll_col = 0;
}

void do_file_bot(void) {
  sel_clear();
  g_view.cursor_row = num_lines - 1;
  g_view.cursor_col = line_len(&g_doc.buf, g_view.cursor_row);
  cursor_sync_rowcol();
}

/* Selection-extending movement variants.
   Each saves the old cursor position as anchor (first call), then moves and
   updates
   g_view.sel_active. */
void do_sel_left(void) {
  int old = g_view.cursor_pos;
  if (g_view.cursor_pos > 0) {
    g_view.cursor_pos--;
    cursor_sync_pos();
  }
  sel_extend(old);
}
void do_sel_right(void) {
  int old = g_view.cursor_pos;
  if (g_view.cursor_pos < gb_len(&g_doc.buf)) {
    g_view.cursor_pos++;
    cursor_sync_pos();
  }
  sel_extend(old);
}
void do_sel_up(void) {
  int old = g_view.cursor_pos;
  if (g_view.cursor_row > 0) {
    g_view.cursor_row--;
    g_view.cursor_col = g_view.goal_col;
    cursor_sync_rowcol();
  }
  sel_extend(old);
}
void do_sel_down(void) {
  int old = g_view.cursor_pos;
  if (g_view.cursor_row < num_lines - 1) {
    g_view.cursor_row++;
    g_view.cursor_col = g_view.goal_col;
    cursor_sync_rowcol();
  }
  sel_extend(old);
}
void do_sel_home(void) {
  int old = g_view.cursor_pos;
  g_view.cursor_col = 0;
  cursor_sync_rowcol();
  sel_extend(old);
}
void do_sel_end(void) {
  int old = g_view.cursor_pos;
  g_view.cursor_col = line_len(&g_doc.buf, g_view.cursor_row);
  cursor_sync_rowcol();
  sel_extend(old);
}
void do_sel_word_left(void) {
  int old = g_view.cursor_pos;
  if (g_view.cursor_pos > 0) {
    while (g_view.cursor_pos > 0 &&
           IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos - 1)))
      g_view.cursor_pos--;
    if (g_view.cursor_pos > 0) {
      if (IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos - 1))) {
        while (g_view.cursor_pos > 0 &&
               IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos - 1)))
          g_view.cursor_pos--;
      } else
        g_view.cursor_pos--;
    }
    cursor_sync_pos();
  }
  sel_extend(old);
}
void do_sel_word_right(void) {
  int old = g_view.cursor_pos;
  int len = gb_len(&g_doc.buf);
  if (g_view.cursor_pos < len) {
    if (IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos))) {
      while (g_view.cursor_pos < len &&
             IS_WORD(gb_get(&g_doc.buf, g_view.cursor_pos)))
        g_view.cursor_pos++;
    } else if (!IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos)))
      g_view.cursor_pos++;
    while (g_view.cursor_pos < len &&
           IS_HSPACE(gb_get(&g_doc.buf, g_view.cursor_pos)))
      g_view.cursor_pos++;
    cursor_sync_pos();
  }
  sel_extend(old);
}
void do_sel_file_top(void) {
  int old = g_view.cursor_pos;
  g_view.cursor_pos = 0;
  g_view.cursor_row = 0;
  g_view.cursor_col = 0;
  g_view.scroll_row = 0;
  g_view.scroll_col = 0;
  sel_extend(old);
}
void do_sel_file_bot(void) {
  int old = g_view.cursor_pos;
  g_view.cursor_row = num_lines - 1;
  g_view.cursor_col = line_len(&g_doc.buf, g_view.cursor_row);
  cursor_sync_rowcol();
  sel_extend(old);
}
void do_select_all(void) {
  g_view.sel_anchor = 0;
  g_view.sel_active = gb_len(&g_doc.buf);
  g_view.cursor_pos = g_view.sel_active;
  cursor_sync_pos();
}

/* ================================================================
 * Reference windows and help
 *
 * What they show is the language's (lang.h); what is done with it - inserting
 * the text chosen, working out what the cursor is on - needs the buffer, so
 * it happens here.
 * ================================================================ */

/* Show the language's reference window number `which` and insert what was
   chosen in it. */
void editor_catalog(int which) {
  if (which >= g_prog.lang->ncatalogs) {
    not_offered();
    return;
  }

  const char *text = g_prog.lang->catalogs[which].pick();
  /* The window is view-only; gate just the insertion so a read-only file can
     be browsed and only prompts right before text is inserted. */
  if (text && editor_confirm_rw()) {
    for (const char *p = text; *p; p++)
      do_insert_char(*p);
  }
}

/* Show the language's help on what the cursor is on. */
void editor_help(void) {
  if (!g_prog.lang->help) {
    not_offered();
    return;
  }
  if (g_view.cursor_row >= num_lines)
    return;
  extract_line(g_view.cursor_row);
  g_prog.lang->help(line_scratch, (int)strlen(line_scratch), g_view.cursor_col);
}
