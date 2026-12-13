/*
 * editor_build.c
 * Building the program with its language's tool, running what it built, and
 * the errors a build reports: reading them, stepping through them, their
 * details and their list.  Part of the editor (editor_int.h).
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <libndls.h>

#include "editor_ui.h"
#include "gfx.h"
#include "settings.h"
#include "editor_int.h"

void diag_nav_reset(void) {
  free(g_diag.items);
  g_diag.items = NULL;
  g_diag.count = 0;
  g_diag.nav_count = 0;
  g_diag.cur = -1;
  g_diag.gap = 0;
  g_diag.total = 0;
  g_diag.edit_done = 0;
}

/*
 * The open file was edited.  Its own diagnostics described lines that may
 * have moved, so they leave the navigation; so do the INCLUDE lines and
 * related locations in it that other diagnostics point through.  The rest of
 * the program's diagnostics stay, still pointing at the right lines.
 */
void diag_file_edited(void) {
  if (g_diag.edit_done)
    return;
  g_diag.edit_done = 1;

  int cur = (g_diag.cur >= 0 && g_diag.cur < g_diag.nav_count)
                ? g_diag.nav[g_diag.cur]
                : -1;
  int kept = 0, cur_pos = -1, after_pos = -1, past = 0;
  for (int i = 0; i < g_diag.nav_count; i++) {
    int di = g_diag.nav[i];
    AsmDiag *d = &g_diag.items[di];
    if (di == cur)
      past = 1;
    if (asmdiag_same_file(d->file, g_doc.path)) {
      if (g_diag.total > 0)
        g_diag.total--;
      continue;
    }
    for (int k = 0; k < d->include_count; k++)
      if (asmdiag_same_file(d->include_stack[k].file, g_doc.path))
        d->include_stack[k].line = -1;
    for (int k = 0; k < d->related_count; k++)
      if (asmdiag_same_file(d->related[k].file, g_doc.path))
        d->related[k].line = -1;
    if (di == cur)
      cur_pos = kept;
    else if (past && after_pos < 0)
      after_pos = kept;
    g_diag.nav[kept++] = di;
  }
  g_diag.nav_count = kept;

  if (cur_pos >= 0) {
    g_diag.cur = cur_pos;
  } else if (cur >= 0) {
    g_diag.cur = (after_pos >= 0 ? after_pos : kept) - 1;
    g_diag.gap = 1;
  }
}

/* ================================================================
 * Build the program with its language's tool
 *
 * The tool, its command line and the name of the program it builds are the
 * language's (lang.h; for ARM, nasm's - see nasmlink.h); this is the editor's
 * half of the exchange, which is the same for any tool that writes a results
 * report (asmdiag.h).
 * ================================================================ */

/* Hand the calculator over to `path` and take the screen back afterwards.
   nl_exec runs the child in this process and returns once it exits. */
static void editor_run_program(const char *path) {
  nl_exec(path, 0, NULL);
  gfx_reinit();
}

/* Move the cursor to a 1-based line/column in the open buffer, clamping both
   to what the buffer actually holds, and scroll it into view. */
void editor_goto_line_col(int line, int col) {
  g_view.cursor_row = (line > num_lines) ? num_lines - 1 : line - 1;
  if (g_view.cursor_row < 0)
    g_view.cursor_row = 0;
  int ll = line_len(&g_doc.buf, g_view.cursor_row);
  g_view.cursor_col = (col >= 1) ? col - 1 : 0;
  if (g_view.cursor_col > ll)
    g_view.cursor_col = ll;
  cursor_sync_rowcol();
  scroll_to_cursor();
}

/* A file a diagnostic mentions, named from the open file's folder (see
   asmdiag_relative_path). */
static void diag_file_name(const char *file, char *out, int outsz) {
  asmdiag_relative_path(file, g_doc.path, out, outsz);
}

static const char *diag_severity_name(const AsmDiag *d) {
  return d->severity == ADIAG_WARNING
             ? "Warning"
             : (d->severity == ADIAG_NOTE ? "Note" : "Error");
}

/* Select the diagnostic at navigation position `nav_pos` (an index into
   g_diag.nav, in [0, g_diag.nav_count)) and describe it in the status bar.
   Diagnostics in the open file move the cursor to their location.  With
   `may_open`, one on a line of another file of the program opens that file
   there.  Otherwise one in a file this one INCLUDEs moves the cursor to the
   INCLUDE that brought that file in, and one with nowhere to go here - no line
   at all, or another file entirely - leaves the cursor alone; both report
   where the diagnostic is, naming the file that included it, so the origin is
   not a mystery. */
void diag_jump_to_nav(int nav_pos, int may_open) {
  g_diag.cur = nav_pos;
  g_diag.gap = 0;
  const AsmDiag *d = &g_diag.items[g_diag.nav[nav_pos]];
  const char *sev = diag_severity_name(d);

  /* "  [+2 rel]" when secondary locations are available in the detail popup.
     Sized for any int so the formatting is provably never truncated. */
  char rel[24] = "";
  if (d->related_count > 0)
    snprintf(rel, sizeof(rel), "  [+%d rel]", d->related_count);

  /* "1/64+" when nasm found more than were kept */
  const char *more = g_diag.total > g_diag.nav_count ? "+" : "";

  int line, col;
  AsmDiagPlace place = asmdiag_locate(d, g_doc.path, &line, &col);

  if (place == ASMDIAG_AT_LINE) {
    editor_goto_line_col(line, col);
    snprintf(g_status.text, sizeof(g_status.text), " %s %d/%d%s, line %d: %s%s",
             sev, nav_pos + 1, g_diag.nav_count, more, line, d->message, rel);
    return;
  }

  /* On a line of another of the program's files: go there, when asked. */
  if (may_open && d->line >= 1 &&
      project_find_file(&g_prog.project, d->file) >= 0 &&
      program_open_at(d->file, d->line, d->col)) {
    snprintf(g_status.text, sizeof(g_status.text),
             " %s %d/%d%s in %s, line %d: %s%s", sev, nav_pos + 1,
             g_diag.nav_count, more, asmdiag_base_name(g_doc.path), d->line,
             d->message, rel);
    return;
  }

  if (place == ASMDIAG_AT_INCLUDE)
    editor_goto_line_col(line, col);

  /* Elsewhere: name the file, its line when it has one, and the immediate
     includer when nasm gave us one (include frames run outermost first, so the
     parent is the last).  Files are named from the open file's folder, so two
     files that share a name never read the same. */
  char at[16] = "";
  if (d->line >= 1)
    snprintf(at, sizeof(at), ":%d", d->line);
  /* The status bar shows about fifty characters, so a name too long for 64
     falls back to its base name (see asmdiag_relative_path). */
  char name[64];
  diag_file_name(d->file, name, sizeof(name));
  if (d->include_count == 0) {
    snprintf(g_status.text, sizeof(g_status.text), " %s %d/%d%s in %s%s: %s%s",
             sev, nav_pos + 1, g_diag.nav_count, more, name, at, d->message,
             rel);
    return;
  }

  /* "from line 3" when the includer is the open file itself */
  const AsmDiagInclude *parent = &d->include_stack[d->include_count - 1];
  char pname[64] = "";
  if (!asmdiag_same_file(parent->file, g_doc.path))
    diag_file_name(parent->file, pname, sizeof(pname));
  snprintf(g_status.text, sizeof(g_status.text),
           " %s %d/%d%s in %s%s (from %s%s%d): %s%s", sev, nav_pos + 1,
           g_diag.nav_count, more, name, at, pname, pname[0] ? ":" : "line ",
           parent->line, d->message, rel);
}

/* After an assemble, read the diagnostics nasm left behind and retain every
   one, wherever it is and whether or not it has a line: those that can be
   placed in the open file are jumped to, and the rest are still reported by
   diag_jump_to_nav - an error that is never mentioned is worse than one that
   cannot be pointed at.  The first entry is selected, preferring one on its
   own line in this file, then one reached through an INCLUDE here.

   Returns what the diagnostics file said: 0 when nasm wrote an empty batch
   (assembled cleanly), a positive count when it reported problems, and -1 when
   there was no file to read - a run nasm 1.2 stopped before assembling, or an
   nasm too old to know the option.  The rest of the file, when it is a results
   report, goes to *rep.  asmdiag_report_outcome() weighs both against nasm's
   exit status. */
static int editor_load_diagnostics(AsmReport *rep) {
  diag_nav_reset();

  g_diag.items = malloc(ASMDIAG_MAX * sizeof(*g_diag.items));
  if (!g_diag.items) {
    /* No memory to keep the batch: the report is still read for how the build
       went, so a failed one is not taken for a success, but there is nothing
       to navigate. */
    static AsmDiag unkept;
    return asmdiag_parse_report(LANG_REPORT_FILE, rep, &unkept, 1);
  }

  int n =
      asmdiag_parse_report(LANG_REPORT_FILE, rep, g_diag.items, ASMDIAG_MAX);
  if (n <= 0) {
    diag_nav_reset();
    return n;
  }
  g_diag.count = n;
  if (rep->version >= 2)
    g_diag.total = rep->errors + rep->warnings;

  int first_line = -1, first_include = -1;
  for (int i = 0; i < g_diag.count && g_diag.nav_count < ASMDIAG_MAX; i++) {
    int line, col;
    AsmDiagPlace place =
        asmdiag_locate(&g_diag.items[i], g_doc.path, &line, &col);
    if (place == ASMDIAG_AT_LINE && first_line < 0)
      first_line = g_diag.nav_count;
    else if (place == ASMDIAG_AT_INCLUDE && first_include < 0)
      first_include = g_diag.nav_count;
    g_diag.nav[g_diag.nav_count++] = i;
  }

  /* never into another file by itself: that takes a keypress */
  if (g_diag.nav_count > 0)
    diag_jump_to_nav(first_line >= 0      ? first_line
                     : first_include >= 0 ? first_include
                                          : 0,
                     0);
  return n;
}

/* Jump to the next / previous diagnostic of the program, opening its file
   when it is in another one, and wrapping around at the ends.  With nothing
   retained (no assemble yet, or every one invalidated by edits) they leave a
   short note instead. */
void editor_diag_next(void) {
  if (g_diag.nav_count == 0) {
    snprintf(g_status.text, sizeof(g_status.text), " No errors to navigate");
    return;
  }
  diag_jump_to_nav((g_diag.cur + 1) % g_diag.nav_count, 1);
}

void editor_diag_prev(void) {
  if (g_diag.nav_count == 0) {
    snprintf(g_status.text, sizeof(g_status.text), " No errors to navigate");
    return;
  }
  /* after a gap, the one before it is g_diag.cur itself */
  int back = g_diag.gap ? 0 : 1;
  diag_jump_to_nav((g_diag.cur - back + g_diag.nav_count) % g_diag.nav_count,
                   1);
}

/* Can the cursor be placed on this secondary location: on a line, in the open
   file or another of the program's? */
static int diag_related_reachable(const AsmDiagRelated *r) {
  return r->line >= 1 && (asmdiag_same_file(r->file, g_doc.path) ||
                          project_find_file(&g_prog.project, r->file) >= 0);
}

/*
 * Detail popup for the currently selected diagnostic: its full message, the
 * INCLUDE chain that led to it, and nasm's secondary locations ("previously
 * defined here" and friends).  Related locations on a line of the program
 * are selectable and Enter goes to one, opening its file if need be; the
 * rest are shown for context only.
 */
void editor_diag_detail(void) {
  if (g_diag.nav_count == 0) {
    snprintf(g_status.text, sizeof(g_status.text), " No diagnostics to show");
    return;
  }

  const AsmDiag *d = &g_diag.items[g_diag.nav[g_diag.cur]];
  const int nrel = d->related_count;
  const int ninc = d->include_count;

  const int WIN_W = GFX_W - 16;
  const int WIN_X = 8;
  const int TITLE_H = 12;
  const int PAD = 5;
  const int HINT_H = 11;
  const int INNER_W = WIN_W - 2 * PAD - 2;
  const int LINE_H = GFX_FONT_H;
  const int SEC_GAP = 3;
  const int MSG_LINES = 3; /* message is wrapped into at most this many */

  /* Height the content wants: location, wrapped message, then the INCLUDE and
     Related sections when present (each a label plus one row per entry), and a
     final note when nasm gave us more than the caps keep. */
  int body_h = PAD + LINE_H + SEC_GAP + MSG_LINES * LINE_H;
  if (ninc)
    body_h += SEC_GAP + LINE_H + ninc * LINE_H;
  if (nrel)
    body_h += SEC_GAP + LINE_H + nrel * LINE_H;
  if (d->related_truncated || d->include_truncated)
    body_h += LINE_H;
  body_h += PAD;

  int WIN_H = TITLE_H + body_h + HINT_H + 2;
  if (WIN_H > GFX_H - 16)
    WIN_H = GFX_H - 16;
  const int WIN_Y = (GFX_H - WIN_H) / 2;

  int sel = 0; /* selected related location */

  while (any_key_pressed())
    msleep(20);

  for (;;) {
    gfx_panel(WIN_X, WIN_Y, WIN_W, WIN_H, TITLE_H);

    /* Title: severity, plus nasm's stable code when it tagged one. */
    char title[64];
    if (d->code[0])
      snprintf(title, sizeof(title), "%s  %s", diag_severity_name(d), d->code);
    else
      snprintf(title, sizeof(title), "%s", diag_severity_name(d));
    gfx_drawstr_clipped(WIN_X + PAD, WIN_Y + 1 + (TITLE_H - GFX_FONT_H) / 2,
                        title, g_default_theme.title_fg,
                        g_default_theme.title_bg, WIN_W - 2 * PAD);

    int body_top = WIN_Y + 1 + TITLE_H;
    int body_bot = WIN_Y + WIN_H - HINT_H - 1;
    gfx_fillrect(WIN_X + 1, body_top, WIN_W - 2, body_bot - body_top,
                 g_default_theme.bg);

    const uint16_t BG = g_default_theme.bg;
    const uint16_t FG = g_default_theme.fg;
    const uint16_t LABEL = g_default_theme.accent;
    const uint16_t DIM = g_default_theme.border_light;
    int tx = WIN_X + 1 + PAD;
    int ty = body_top + PAD;

    /* Where the diagnostic is, in file:line:col form (line and col only when
       known: a file-level error such as an include cycle has neither). */
    char name[128], loc[160];
    diag_file_name(d->file, name, sizeof(name));
    if (d->line < 1)
      snprintf(loc, sizeof(loc), "%s", name);
    else if (d->col >= 1)
      snprintf(loc, sizeof(loc), "%s:%d:%d", name, d->line, d->col);
    else
      snprintf(loc, sizeof(loc), "%s:%d", name, d->line);
    gfx_drawstr_clipped(tx, ty, loc, LABEL, BG, INNER_W);
    ty += LINE_H + SEC_GAP;

    ui_draw_wrapped(d->message, tx, ty, INNER_W, MSG_LINES, FG, BG);
    ty += MSG_LINES * LINE_H;

    /* INCLUDE chain, outermost includer first (nasm's order). */
    if (ninc && ty + LINE_H <= body_bot) {
      ty += SEC_GAP;
      gfx_drawstr_clipped(tx, ty, "Included from:", LABEL, BG, INNER_W);
      ty += LINE_H;
      for (int i = 0; i < ninc && ty + LINE_H <= body_bot; i++) {
        char fname[128], fr[160];
        diag_file_name(d->include_stack[i].file, fname, sizeof(fname));
        if (d->include_stack[i].line >= 1)
          snprintf(fr, sizeof(fr), "  %s:%d", fname, d->include_stack[i].line);
        else /* edited since the build: the line may have moved */
          snprintf(fr, sizeof(fr), "  %s", fname);
        gfx_drawstr_clipped(tx, ty, fr, FG, BG, INNER_W);
        ty += LINE_H;
      }
    }

    /* Secondary locations; the reachable ones are selectable. */
    if (nrel && ty + LINE_H <= body_bot) {
      ty += SEC_GAP;
      gfx_drawstr_clipped(tx, ty, "Related:", LABEL, BG, INNER_W);
      ty += LINE_H;
      for (int i = 0; i < nrel && ty + LINE_H <= body_bot; i++) {
        const AsmDiagRelated *r = &d->related[i];
        int reachable = diag_related_reachable(r);
        char rname[128], row[224];
        diag_file_name(r->file, rname, sizeof(rname));
        if (r->line >= 1)
          snprintf(row, sizeof(row), "%c %s:%d %s", i == sel ? '>' : ' ',
                   rname, r->line, r->message);
        else
          snprintf(row, sizeof(row), "%c %s %s", i == sel ? '>' : ' ', rname,
                   r->message);
        uint16_t rbg = (i == sel) ? g_default_theme.accent : BG;
        uint16_t rfg = (i == sel) ? g_default_theme.accent_text
                                  : (reachable ? FG : DIM);
        gfx_fillrect(WIN_X + 1, ty, WIN_W - 2, LINE_H, rbg);
        gfx_drawstr_clipped(tx, ty, row, rfg, rbg, INNER_W);
        ty += LINE_H;
      }
    }

    if ((d->related_truncated || d->include_truncated) &&
        ty + LINE_H <= body_bot)
      gfx_drawstr_clipped(tx, ty, "(more not shown)", DIM, BG, INNER_W);

    int hy = WIN_Y + WIN_H - HINT_H - 1;
    gfx_hline(WIN_X + 1, hy, WIN_W - 2, g_default_theme.border_light);
    gfx_fillrect(WIN_X + 1, hy + 1, WIN_W - 2, HINT_H - 1, BG);
    gfx_drawstr_clipped(WIN_X + PAD, hy + 2,
                        nrel ? "Up/Down: select   Enter: jump   Esc: close"
                             : "Esc: close",
                        FG, BG, WIN_W - 2 * PAD);
    gfx_flip();

    /* gfx_poll_nav() does not block, so idle until something is pressed
       instead of spinning on a full redraw (the shared modal convention). */
    NavAction a;
    for (;;) {
      a = gfx_poll_nav();
      if (a != NAV_NONE)
        break;
      msleep(16);
      idle();
    }

    if (a == NAV_ESC) {
      while (any_key_pressed())
        msleep(20);
      return;
    }
    if (a == NAV_UP && nrel)
      sel = (sel - 1 + nrel) % nrel;
    else if (a == NAV_DOWN && nrel)
      sel = (sel + 1) % nrel;
    else if (a == NAV_ENTER && nrel) {
      const AsmDiagRelated *r = &d->related[sel];
      while (any_key_pressed())
        msleep(20);
      if (diag_related_reachable(r) &&
          program_open_at(r->file, r->line, r->col)) {
        snprintf(g_status.text, sizeof(g_status.text), " %s, line %d: %s",
                 asmdiag_base_name(g_doc.path), r->line, r->message);
        return;
      }
      /* Nowhere to go: say so rather than moving the cursor somewhere
         misleading. */
      char rname[128];
      diag_file_name(r->file, rname, sizeof(rname));
      if (r->line >= 1)
        snprintf(g_status.text, sizeof(g_status.text),
                 " %s:%d is not in this program", rname, r->line);
      else
        snprintf(g_status.text, sizeof(g_status.text),
                 " %s has changed since the build", rname);
      return;
    }
  }
}

/* ================================================================
 * Diagnostics panel
 *
 * The whole batch at once, rather than stepping through it with Ctrl+N.
 * Diagnostics that can be placed in the open file - on their own line, or at
 * the INCLUDE that brought their file in - can be jumped to; the rest (no line,
 * or a file this one does not include) are listed and dimmed, since there is
 * nowhere in this buffer to go - which is exactly the distinction list_pick's
 * `actionable` flags express.
 * ================================================================ */
/* Wide enough for a full diagnostic message (AsmDiag carries up to 192 chars)
   plus the severity and the longest location prefix, so scrolling sideways
   reveals the whole text rather than running into a truncation of our own
   making.  The rows live only while the panel is open. */
#define DIAG_ROW_LEN 344

static const char *g_diag_row_ptrs[ASMDIAG_MAX];
static char g_diag_actionable[ASMDIAG_MAX];

void editor_diag_panel(void) {
  if (g_diag.nav_count == 0) {
    snprintf(g_status.text, sizeof(g_status.text), " No diagnostics to list");
    return;
  }

  char(*rows)[DIAG_ROW_LEN] = malloc((size_t)g_diag.nav_count * sizeof(*rows));
  if (!rows) {
    snprintf(g_status.text, sizeof(g_status.text),
             " Not enough memory to list the diagnostics");
    return;
  }

  for (int i = 0; i < g_diag.nav_count; i++) {
    const AsmDiag *d = &g_diag.items[g_diag.nav[i]];
    char sev = d->severity == ADIAG_WARNING ? 'W'
               : d->severity == ADIAG_NOTE  ? 'N'
                                            : 'E';
    int line, col;
    AsmDiagPlace place = asmdiag_locate(d, g_doc.path, &line, &col);

    if (place == ASMDIAG_AT_LINE)
      snprintf(rows[i], DIAG_ROW_LEN, "%c  Ln %-5d %s", sev, d->line,
               d->message);
    else {
      /* Name the file, since the line number alone would be misleading. */
      char name[128];
      diag_file_name(d->file, name, sizeof(name));
      if (d->line >= 1)
        snprintf(rows[i], DIAG_ROW_LEN, "%c  %s:%d  %s", sev, name,
                 d->line, d->message);
      else
        snprintf(rows[i], DIAG_ROW_LEN, "%c  %s  %s", sev, name,
                 d->message);
    }

    g_diag_row_ptrs[i] = rows[i];
    /* Enter can go to its line, or to the INCLUDE that brought it in. */
    g_diag_actionable[i] =
        (char)(place != ASMDIAG_NOWHERE ||
               (d->line >= 1 &&
                project_find_file(&g_prog.project, d->file) >= 0));
  }

  /* When nasm found more than we kept, say how many it found; without its
     count, a full batch means there may be more, so the count is a floor. */
  char title[48];
  if (g_diag.total > g_diag.nav_count)
    snprintf(title, sizeof(title), "Diagnostics  (%d of %d)", g_diag.nav_count,
             g_diag.total);
  else if (g_diag.count >= ASMDIAG_MAX)
    snprintf(title, sizeof(title), "Diagnostics  (%d+)", g_diag.nav_count);
  else
    snprintf(title, sizeof(title), "Diagnostics  (%d)", g_diag.nav_count);

  int sel = list_pick(title, g_diag_row_ptrs, g_diag_actionable,
                      g_diag.nav_count, g_diag.cur,
                      "Enter:go  <>:scroll  Esc:close");
  free(rows);
  if (sel < 0)
    return;

  /* Selecting one also makes it the current entry, so Ctrl+N and Ctrl+P
     carry on from where the panel left off. */
  jump_push();
  diag_jump_to_nav(sel, 1);
}

/* `word` with its first letter in lower case, for the middle of a sentence. */
static const char *lower_first(const char *word, char *buf, int bufsz) {
  snprintf(buf, (size_t)bufsz, "%s", word);
  buf[0] = (char)tolower((unsigned char)buf[0]);
  return buf;
}

/* Say what a build that did not succeed came to.  Errors with diagnostics
   were already jumped to by editor_load_diagnostics; every other outcome has
   nothing to jump to, so it is explained instead of passing in silence. */
static void editor_report_build(const LangBuild *b, AsmBuildOutcome outcome,
                                int status) {
  char first[96], word[32];

  switch (outcome) {
  case ASMBUILD_NOT_STARTED: {
    snprintf(first, sizeof(first), "%s could not be started.", b->tool);
    const char *body[] = {first, "Check the path in Settings > Preferences,",
                          "or free some memory."};
    gfx_window_alert(b->verb, body, 3, "OK");
    break;
  }
  case ASMBUILD_NO_REPORT: {
    snprintf(first, sizeof(first), "%s could not write its report to",
             b->tool);
    const char *body[] = {first, LANG_REPORT_FILE,
                          "so the result of the build is unknown."};
    gfx_window_alert(b->verb, body, 3, "OK");
    break;
  }
  case ASMBUILD_REFUSED: {
    snprintf(first, sizeof(first), "%s will not build this file: its",
             b->tool);
    const char *body[] = {first, "program would replace the source.",
                          "Rename the source so that they differ."};
    gfx_window_alert(b->verb, body, 3, "OK");
    break;
  }
  case ASMBUILD_DECLINED: /* Ndless has already said why */
    snprintf(g_status.text, sizeof(g_status.text), " %s did not run", b->tool);
    break;
  case ASMBUILD_NOT_RUN: /* cancelled in the tool, or it refused and said so */
    snprintf(g_status.text, sizeof(g_status.text), " Nothing was %s",
             lower_first(b->done, word, sizeof(word)));
    break;
  case ASMBUILD_FAILED:
    snprintf(g_status.text, sizeof(g_status.text),
             " %s failed (%s status %d), no details", b->noun, b->tool,
             status);
    break;
  case ASMBUILD_UNKNOWN:
    snprintf(g_status.text, sizeof(g_status.text), " No report from %s%s",
             b->tool, b->no_report_note ? b->no_report_note : "");
    break;
  case ASMBUILD_ERRORS:
    /* jumped to already - unless there was no memory to keep them */
    if (g_diag.nav_count == 0)
      snprintf(g_status.text, sizeof(g_status.text),
               " %s failed; not enough memory to list its errors", b->noun);
    break;
  case ASMBUILD_OK:
    break;
  }
}

/* What Ctrl+B builds and Ctrl+R runs: the program's root, whichever of its
   files is open - an included file cannot be built alone. */
const char *build_target(void) {
  const char *root = project_root(&g_prog.project);
  return root ? root : g_doc.path;
}

/* Build the program (Ctrl+B) and, when it built, offer to run it. */
void editor_build(void) {
  const LangBuild *b = g_prog.lang->build;
  if (!b) {
    not_offered();
    return;
  }

  char first[96], word[32];

  if (b->tool_path()[0] == '\0') {
    snprintf(first, sizeof(first), "No %s executable path is set.", b->tool);
    const char *body[] = {first,
                          "Please configure it in Settings > Preferences."};
    gfx_window_alert(b->verb, body, 2, "OK");
    return;
  }

  {
    struct stat st;
    if (stat(b->tool_path(), &st) != 0) {
      snprintf(first, sizeof(first),
               "The configured %s executable was not found.", b->tool);
      const char *body[] = {first,
                            "Check the path in Settings > Preferences."};
      gfx_window_alert(b->verb, body, 2, "OK");
      return;
    }
  }

  if (g_doc.path[0] == '\0') {
    snprintf(first, sizeof(first), "Save it now before %s.",
             lower_first(b->doing, word, sizeof(word)));
    const char *body[] = {"The file has not been saved yet.", first};
    int choice = gfx_window_confirm2(b->verb, body, 2, "Save Now", "Cancel");
    if (choice != 0)
      return;
    if (!editor_save_as())
      return; /* User cancelled the Save As dialog */

    /* Under its name the file may be in another language, or in none. */
    if (g_prog.lang->build != b) {
      not_offered();
      return;
    }
  } else if (g_doc.modified) {
    char save_and[48];
    snprintf(first, sizeof(first), "Save before %s?",
             lower_first(b->doing, word, sizeof(word)));
    snprintf(save_and, sizeof(save_and), "Save & %s", b->verb);
    const char *body[] = {"The file has unsaved changes.", first};
    int choice = gfx_window_confirm2(b->verb, body, 2, save_and, "Cancel");
    if (choice != 0)
      return;
    if (!editor_do_save())
      return;
  }

  /* Built: the program's root, whichever of its files is open.  Copied, as
     the program may be re-read before the tool runs. */
  char target[sizeof(g_doc.path)];
  snprintf(target, sizeof(target), "%s", build_target());

  /* The tool is told not to ask anything, so what it would have asked is
     asked here: in which format to build, unless Preferences already says. */
  const char *format = NULL;
  if (b->nformats > 0) {
    int fmt = b->format ? b->format() : -1;
    if (fmt < 0 || fmt >= b->nformats) {
      /* (a dialog has two buttons: the first two formats are offered) */
      fmt = b->nformats < 2
                ? 0
                : gfx_window_confirm2("Output Format",
                                      (const char **)b->format_help,
                                      b->nformat_help, b->formats[0].name,
                                      b->formats[1].name);
      if (fmt < 0)
        return;
    }
    format = b->formats[fmt].id;
  }

  /* The command line the tool is given. */
  char **argv;
  int argc =
      b->command(target, format, LANG_REPORT_FILE, gfx_framebuffer(), &argv);
  if (argc == 0) {
    snprintf(first, sizeof(first), "to pass to %s.", b->tool);
    const char *body[] = {"The file's path is too long", first};
    gfx_window_alert(b->verb, body, 2, "OK");
    return;
  }

  /* Clear any stale report from a previous run so a cancelled build (which
     never rewrites the file) is never mistaken for this run. */
  remove(LANG_REPORT_FILE);

  /* The tool leaves the screen alone, so this stays up while it works. */
  snprintf(g_status.text, sizeof(g_status.text), " %s %s...", b->doing,
           asmdiag_base_name(target));
  render_all();

  int status = nl_exec(b->tool_path(), argc, argv);
  /*
   * nl_exec returns after the child exits (or immediately if it could not
   * be launched).  The child may have re-initialised or restored the LCD
   * mode, so claim the screen back before drawing anything.
   */
  gfx_reinit();
  g_status.text[0] = '\0';

  /* Read the tool's report and jump to the first error in this file.
     Static: this frame's size is stack the tool does not get. */
  static AsmReport rep;
  int ndiag = editor_load_diagnostics(&rep);

  AsmBuildOutcome outcome = asmdiag_report_outcome(status, &rep, ndiag);
  if (outcome != ASMBUILD_OK) {
    /* The list first, as a summary of what failed, before working through
       it.  A tool without results reports has just shown its own. */
    if (outcome == ASMBUILD_ERRORS && rep.version >= 2 &&
        g_settings.error_list)
      editor_diag_panel();
    editor_report_build(b, outcome, status);
    return;
  }

  /* A clean build is the only case worth offering to run.  Ask first: the
     program takes over the calculator, and a faulty one can take nStudio down
     with it. */
  /* what is on disk now matches the program */
  snprintf(g_prog.built_root, sizeof(g_prog.built_root), "%s", target);
  g_prog.build_stale = 0;
  g_prog.root_is_built = 1;

  /* What the tool says it built; one that does not say leaves it to the
     language's rule. */
  char outpath[1024];
  struct stat ost;
  if (rep.output[0])
    snprintf(outpath, sizeof(outpath), "%s", rep.output);
  else if (!b->output_path(target, outpath, sizeof(outpath)))
    return;
  if (stat(outpath, &ost) != 0)
    return;

  char line1[288], line2[288];
  const char *body[] = {line1, line2, "Run it now?"};
  if (rep.version >= 2) {
    const char *fmt_name = rep.format;
    for (int i = 0; i < b->nformats; i++)
      if (!strcmp(rep.format, b->formats[i].id))
        fmt_name = b->formats[i].name;
    snprintf(line1, sizeof(line1), "%s %s", b->done,
             asmdiag_base_name(outpath));
    snprintf(line2, sizeof(line2), "(%s, %d bytes)", fmt_name, rep.code_size);
  } else {
    snprintf(line1, sizeof(line1), "%s succeeded.", b->noun);
    snprintf(line2, sizeof(line2), "Output: %s", asmdiag_base_name(outpath));
  }
  if (gfx_window_confirm2(b->verb, body, 3, "Run", "Close") == 0)
    editor_run_program(outpath);
}

/*
 * Run the program already built from the program's root, without
 * rebuilding.  Runs straight away when the build is newer than the source;
 * when it is older - or the buffer has unsaved edits - it says so first, since
 * the program about to run will not contain those changes.
 */
void editor_run_build(void) {
  const LangBuild *b = g_prog.lang->build;
  if (!b) {
    not_offered();
    return;
  }

  char outpath[1024];
  const char *target = build_target();
  if (!b->output_path(target, outpath, sizeof(outpath))) {
    static const char *body[] = {"This buffer has not been saved,",
                                 "so there is no build to run."};
    gfx_window_alert("Run", body, 2, "OK");
    return;
  }

  struct stat ost;
  if (stat(outpath, &ost) != 0) {
    char line[288], hint[64];
    snprintf(line, sizeof(line), "No %s found.", asmdiag_base_name(outpath));
    snprintf(hint, sizeof(hint), "%s with Ctrl+B first.", b->verb);
    const char *body[] = {line, hint};
    gfx_window_alert("Run", body, 2, "OK");
    return;
  }

  /*
   * Warn when what we are about to run no longer matches the source.
   *
   * Two things prove that outright: unsaved edits in the buffer, and any change
   * to the program's files since its last successful build in this session
   * (another program's build says nothing about this one).  Both are tracked
   * here rather than
   * asked of the filesystem, because Ndless does not fill in a modification
   * time - stat() reports zero - so a timestamp comparison silently never
   * fires on the calculator.  It is still attempted, guarded on both stamps
   * looking real, to catch a build left over from an earlier session on a
   * platform that does report times.
   */
  struct stat sst;
  int stale = g_doc.modified || (g_prog.root_is_built && g_prog.build_stale);
  if (!stale && stat(target, &sst) == 0 && sst.st_mtim.tv_sec > 0 &&
      ost.st_mtim.tv_sec > 0)
    stale = sst.st_mtim.tv_sec > ost.st_mtim.tv_sec;
  if (stale) {
    char line[288];
    snprintf(line, sizeof(line), "%s is older than the source.",
             asmdiag_base_name(outpath));
    const char *body[] = {line, "Run it anyway, without rebuilding?"};
    if (gfx_window_confirm2("Run", body, 2, "Run Anyway", "Cancel") != 0)
      return;
  }

  editor_run_program(outpath);
}
