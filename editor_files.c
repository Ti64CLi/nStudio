/*
 * editor_files.c
 * The file being edited and the program around it: loading and saving, Open
 * and Save As, and moving between the program's files - to a label's
 * definition, through an INCLUDE, to a reference - with the jump trail that
 * leads back.  Part of the editor (editor_int.h).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "browser.h"
#include "editor_ui.h"
#include "fileio.h"
#include "gfx.h"
#include "settings.h"
#include "editor_int.h"

/* ================================================================
 * Jump-back stack
 *
 * Anything that moves the cursor somewhere the user did not navigate to by
 * hand - a label definition, a browser pick, go-to-line, a diagnostic's
 * related location, following an INCLUDE - first records where they were, so
 * they can step back the way they came.  Each mark carries its file as well as
 * its offset, so a jump that opened another file is walked back the same way
 * as one inside a single buffer, reopening what it left.
 *
 * Offsets are clamped when popped, so editing after a jump leaves them
 * approximate rather than wrong; that is friendlier than discarding the trail
 * on every keystroke.  Choosing a file in the browser does discard it, being a
 * decision to work elsewhere rather than a step in a trail.
 *
 * Error cycling (Ctrl+N / Ctrl+P) deliberately does not push: it already
 * moves in both directions, and recording each step would bury the position
 * the user actually wants to come back to.
 * ================================================================ */

/* Remember the current position as a place to come back to. */
void jump_push(void) {
  if (g_jumps.count == JUMP_STACK_MAX) {
    /* Full: drop the oldest so the most recent trail is the one kept. */
    memmove(g_jumps.marks, g_jumps.marks + 1,
            sizeof(g_jumps.marks[0]) * (JUMP_STACK_MAX - 1));
    g_jumps.count--;
  }
  JumpMark *m = &g_jumps.marks[g_jumps.count++];
  strncpy(m->path, g_doc.path, sizeof(m->path) - 1);
  m->path[sizeof(m->path) - 1] = '\0';
  m->pos = g_view.cursor_pos;
}

void jump_stack_clear(void) { g_jumps.count = 0; }

/* Read `path` into the fresh buffer `g`.  Text has CRLF normalised to LF,
   with *crlf recording the file's style so it round-trips on save.  A binary
   file - told by its content, whatever it is called - is kept byte-exact, NUL
   bytes included, so that it is not truncated and round-trips too; *binary
   then says so, and it opens read-only. */
GbLoadResult load_file(const char *path, GapBuf *g, int *crlf,
                       int *binary) {
  return gb_load_file(g, path, GB_GUESS, crlf, binary);
}

/* Start an empty program in `lang`, read as that language reads files. */
static void program_start(const Language *lang) {
  g_prog.lang = lang;
  g_prog.chosen = 0;
  project_close(&g_prog.project);
  project_init(&g_prog.project, lang_project(lang));
}

/* A new program starts without the previous one's diagnostics, and is the
   one built only if its root is. */
static void program_started(void) {
  diag_nav_reset();
  const char *root = project_root(&g_prog.project);
  g_prog.root_is_built = root && strcmp(root, g_prog.built_root) == 0;
}

/* Make the open file the root of a new program in `lang`, as the user chose
   (Open As). */
static void program_choose(const Language *lang) {
  program_start(lang);
  if (g_doc.path[0])
    project_open(&g_prog.project, g_doc.path);
  g_prog.chosen = 1;
  program_started();
}

/*
 * Keep the program while the open file belongs to it; otherwise make the open
 * file the root of a new one, in the language that claims it (an untitled
 * buffer has no program, and the default language).  A new program starts
 * without the previous one's diagnostics.  Returns 1 when the program
 * changed.
 */
int program_follow(void) {
  if (g_doc.path[0] == '\0') {
    if (!project_root(&g_prog.project) &&
        (g_prog.chosen || g_prog.lang == lang_default()))
      return 0;
    program_start(lang_default());
  } else if (project_find_file(&g_prog.project, g_doc.path) >= 0) {
    return 0;
  } else {
    program_start(lang_for_path(g_doc.path));
    project_open(&g_prog.project, g_doc.path);
  }
  program_started();
  return 1;
}

/* Read the open file as a language chosen from a list, whatever its name
   says: it then roots a program in that language, until a file outside that
   program is opened. */
void editor_open_as(void) {
  enum { MAX_LANGS = 16 };
  static char text[MAX_LANGS][48];
  const char *rows[MAX_LANGS];
  int n = lang_count() < MAX_LANGS ? lang_count() : MAX_LANGS;
  int current = 0;
  for (int i = 0; i < n; i++) {
    const Language *l = lang_at(i);
    snprintf(text[i], sizeof(text[i]), "%s%s", l->name,
             l == g_prog.lang ? "  (current)" : "");
    rows[i] = text[i];
    if (l == g_prog.lang)
      current = i;
  }

  int sel = list_pick("Open As", rows, NULL, n, current,
                      "Enter:read as  Esc:cancel");
  if (sel < 0 || lang_at(sel) == g_prog.lang)
    return;
  program_choose(lang_at(sel));
  snprintf(g_status.text, sizeof(g_status.text), " Reading as %s",
           g_prog.lang->name);
}

/* Say that `path` could not be opened.  It is never shown as an empty buffer
   instead, since saving that would replace the file with nothing. */
void load_failed_alert(const char *path) {
  char line[288];
  snprintf(line, sizeof(line), "Could not open %s.", report_base_name(path));
  const char *body[] = {line, "Not enough memory, or the file could",
                        "not be read in full."};
  gfx_window_alert("Open", body, 3, "OK");
}

/* Write a run of bytes, expanding '\n' to "\r\n" when in CRLF mode.
   Returns 1 on success, 0 if the stream reported a short write / error. */
static int write_bytes(FILE *f, const char *p, int n) {
  if (!g_doc.crlf)
    return fwrite(p, 1, (size_t)n, f) == (size_t)n;

  for (int i = 0; i < n; i++) {
    if (p[i] == '\n' && fputc('\r', f) == EOF)
      return 0;
    if (fputc((unsigned char)p[i], f) == EOF)
      return 0;
  }
  return 1;
}

/* Writer for write_file_atomic: emit the gap buffer's two contiguous halves,
   translating line endings for CRLF files.  Returns 0 on a short write. */
static int gapbuf_writer(FILE *f, void *ctx) {
  (void)ctx;
  int ok = 1;
  if (g_doc.buf.gap_lo > 0)
    ok = write_bytes(f, g_doc.buf.buf, g_doc.buf.gap_lo);
  int after_len = g_doc.buf.size - g_doc.buf.gap_hi;
  if (ok && after_len > 0)
    ok = write_bytes(f, g_doc.buf.buf + g_doc.buf.gap_hi, after_len);
  return ok;
}

/*
 * Save the buffer to `path` atomically: write_file_atomic() writes the content
 * to a verified sibling temporary and only then replaces the destination, so a
 * failed save can never truncate or corrupt existing work.
 *
 * Returns 1 only when `path` holds the fully written new content.
 */
static int save_file(const char *path) {
  return write_file_atomic(path, gapbuf_writer, NULL);
}

/* ================================================================
 * File operations: Open and Save As
 * ================================================================ */

/* Replace the buffer with `path`, discarding everything that described the
   previous file: cursor, selection and undo history.  Callers are
   responsible for offering to save first.  What describes the program - its
   diagnostics, its build's currency - is kept while `path` belongs to it, and
   starts afresh with a new one (program_follow).

   The new file is read before the current one is let go, so one that cannot
   be loaded leaves the editor exactly as it was: returns 0 in that case, after
   saying so, and 1 once the switch is made. */
static int editor_switch_to(const char *path) {
  char newpath[sizeof(g_doc.path)];
  strncpy(newpath, path, sizeof(newpath) - 1);
  newpath[sizeof(newpath) - 1] = '\0';

  GapBuf nb;
  int crlf, binary;
  if (load_file(newpath, &nb, &crlf, &binary) == GB_LOAD_FAILED) {
    gb_free(&nb);
    load_failed_alert(newpath);
    return 0;
  }

  settings_remember_file_dir(newpath);

  strcpy(g_doc.path, newpath);
  gb_free(&g_doc.buf);
  g_doc.buf = nb;
  g_doc.crlf = crlf;
  rebuild_lines(&g_doc.buf);
  g_view.cursor_pos = 0;
  g_view.cursor_row = 0;
  g_view.cursor_col = 0;
  g_view.goal_col = 0;
  g_view.scroll_row = 0;
  g_view.scroll_col = 0;
  g_view.sel_anchor = SEL_NONE;
  g_view.sel_active = 0;
  undo_forget();
  g_doc.modified = 0;
  g_doc.readonly = binary;
  g_diag.edit_done = 0; /* a new visit: its first edit drops its diagnostics */
  program_follow();
  /* The jump trail is deliberately not cleared here: it records the file each
     mark belongs to, so it survives following an INCLUDE.  Callers that mean
     to abandon it say so. */
  return 1;
}

void editor_open_file(void) {
  if (g_doc.modified) {
    int choice = prompt_unsaved();
    if (choice == 1) {
      if (!editor_do_save())
        return; /* save failed or was cancelled - keep current buffer */
    } else if (choice == 0)
      return; /* cancel */
  }

  char start_dir[512];
  strncpy(start_dir, g_doc.path, sizeof(start_dir) - 1);
  start_dir[sizeof(start_dir) - 1] = '\0';
  char *slash = strrchr(start_dir, '/');
  if (slash)
    *slash = '\0';
  else
    /* Untitled buffer: reopen at the last-visited directory. */
    strncpy(start_dir, g_settings.last_dir, sizeof(start_dir) - 1);

  char newpath[1024] = "";
  if (!browser_pick_file(start_dir, lang_is_source, newpath,
                         sizeof(newpath)))
    return;

  if (editor_switch_to(newpath))
    jump_stack_clear(); /* picking a file starts elsewhere: no navigating */
}

/* Save As: pick a directory, then enter a filename; saves as dir/name.tns.
   Returns 1 if the file was written, 0 on cancel or failure. */
int editor_save_as(void) {
  char start_dir[512];
  strncpy(start_dir, g_doc.path, sizeof(start_dir) - 1);
  start_dir[sizeof(start_dir) - 1] = '\0';
  char *slash = strrchr(start_dir, '/');
  if (slash)
    *slash = '\0';
  else
    /* Untitled buffer: reopen at the last-visited directory. */
    strncpy(start_dir, g_settings.last_dir, sizeof(start_dir) - 1);

  char destdir[1024] = "";
  if (!browser_pick_dir(start_dir, destdir, sizeof(destdir)))
    return 0;

  /* destdir is already a directory (not a file path). */
  settings_set_last_dir(destdir);

  char fname[128] = "";
  {
    const char *base = strrchr(g_doc.path, '/');
    base = base ? base + 1 : g_doc.path;
    strncpy(fname, base, sizeof(fname) - 1);
    fname[sizeof(fname) - 1] = '\0';
    /* Strip a trailing ".tns" suffix only (not any embedded ".tns"). */
    int fl = (int)strlen(fname);
    if (fl >= 4 && strcmp(fname + fl - 4, ".tns") == 0)
      fname[fl - 4] = '\0';
  }
  if (!gfx_input_filename("Save As", "Filename (no extension):", fname,
                          sizeof(fname)))
    return 0;

  if (fname[0] == '\0') {
    const char *body[] = {"Filename cannot be empty."};
    gfx_window_alert("Save As", body, 1, "OK");
    return 0;
  }

  char newpath[2048];

  const char *ext = g_prog.lang->extension ? g_prog.lang->extension() : "";
  if (!strchr(fname, '.') && ext[0]) {
    snprintf(newpath, sizeof(newpath), "%s/%s.%s.tns", destdir, fname, ext);
  } else {
    int len = strlen(fname);
    if (len >= 4 && strcmp(fname + len - 4, ".tns") == 0) {
      snprintf(newpath, sizeof(newpath), "%s/%s", destdir, fname);
    } else {
      snprintf(newpath, sizeof(newpath), "%s/%s.tns", destdir, fname);
    }
  }

  if (save_file(newpath)) {
    strncpy(g_doc.path, newpath, sizeof(g_doc.path) - 1);
    g_doc.path[sizeof(g_doc.path) - 1] = '\0';
    g_doc.modified = 0;
    g_doc.saved = 1;
    /* Under its new name the file is in the program only if the program
       already included that name; otherwise it roots a new one - in the
       language the user chose, if they did, whatever the new name says. */
    const Language *chosen = g_prog.chosen ? g_prog.lang : NULL;
    if (!program_follow())
      project_file_saved(&g_prog.project, g_doc.path);
    else if (chosen && chosen != g_prog.lang)
      program_choose(chosen);
    else if (chosen)
      g_prog.chosen = 1;
    return 1;
  }
  const char *body[] = {"Could not write to the specified path.",
                        "Check that the directory exists and is writable."};
  gfx_window_alert("Save As Failed", body, 2, "OK");
  return 0;
}

/* Save the buffer, routing Untitled buffers through Save As and
   reporting write failures.  Returns 1 if the file is on disk. */
int editor_do_save(void) {
  if (g_doc.path[0] == '\0')
    return editor_save_as();
  if (!save_file(g_doc.path)) {
    const char *body[] = {"Could not write the file.",
                          "Check that the location is writable."};
    gfx_window_alert("Save Failed", body, 2, "OK");
    return 0;
  }
  g_doc.modified = 0;
  g_doc.saved = 1;
  project_file_saved(&g_prog.project, g_doc.path); /* its labels and includes */
  return 1;
}

/* ================================================================
 * Moving around the program
 * ================================================================ */

/*
 * Go to a 1-based line and column of `path`, a file of the program, the way
 * any jump goes: the trail remembers where we were, so Ctrl+Shift+Enter comes
 * back, and unsaved changes are offered for saving before another file is
 * opened.  Returns 1 once there, 0 when it did not happen - the file is gone
 * or unreadable, or the user chose to stay.
 */
int program_open_at(const char *path, int line, int col) {
  if (report_same_file(path, g_doc.path)) {
    jump_push();
    editor_goto_line_col(line, col);
    return 1;
  }

  /* copied first: saving may re-read the program, and `path` with it */
  char target[sizeof(g_doc.path)];
  struct stat st;
  if (!report_normalize_path(path, target, sizeof(target)) ||
      stat(target, &st) != 0)
    return 0;

  if (g_doc.modified) {
    int choice = prompt_unsaved();
    if (choice == 1) {
      if (!editor_do_save())
        return 0;
    } else if (choice == 0) {
      return 0;
    }
  }

  jump_push();
  if (!editor_switch_to(target)) {
    g_jumps.count--; /* still here, so there is nothing to come back from */
    return 0;
  }
  editor_goto_line_col(line, col);
  return 1;
}

/* Program file `f`, named from the open file's folder. */
static void program_file_name(int f, char *out, int outsz) {
  report_relative_path(project_path(&g_prog.project, f), g_doc.path, out,
                       outsz);
}

/* "program" when the open file is not all there is, "file" otherwise. */
static const char *program_noun(void) {
  return g_prog.project.nfiles > 1 ? "program" : "file";
}

/* ================================================================
 * Labels
 *
 * A label is looked for in the open file first - its buffer, unsaved edits
 * and all - then in the program's other files, through the index
 * (project.h).  What defines one is the language's rule, which the index
 * uses too.  The list UI lives in editor_ui.c.
 * ================================================================ */

/* The label `line` defines in the program's language: copied into `out`,
   returning its length, or 0 when it defines none. */
static int line_label(const char *line, char *out, int outsz) {
  return lang_project(g_prog.lang)->symbol_def(line, out, outsz);
}

/* Line (0-based) of the open file's definition of `name`, or -1.
   Case-sensitive, as the program index is: in ARM, "LOOP" does not refer
   to "loop", and saying it does would contradict the build tool. */
static int buffer_label_line(const char *name) {
  char found[MAX_LABEL_LEN];
  for (int row = 0; row < num_lines; row++) {
    extract_line(row);
    if (line_label(line_scratch, found, sizeof(found)) &&
        strcmp(found, name) == 0)
      return row;
  }
  return -1;
}

/* Open the label browser on every label of the program: the open file's
   first, then the other files' in include order.  Returns 1 if the cursor
   moved. */
int editor_label_browser(void) {
  if (!g_prog.lang->project) {
    not_offered();
    return 0;
  }

  int here = project_find_file(&g_prog.project, g_doc.path);
  char found[MAX_LABEL_LEN];

  int nhere = 0;
  for (int row = 0; row < num_lines; row++) {
    extract_line(row);
    if (line_label(line_scratch, found, sizeof(found)))
      nhere++;
  }
  int n = nhere;
  for (int i = 0; i < g_prog.project.nsyms; i++)
    if (g_prog.project.syms[i].file != here)
      n++;

  /* Only for as long as the browser is open: a program's labels can be many,
     and nothing else needs them. */
  LabelEntry *labels = malloc((size_t)(n > 0 ? n : 1) * sizeof(*labels));
  int *files = malloc((size_t)(n > 0 ? n : 1) * sizeof(*files));
  char(*names)[48] = malloc(
      (size_t)(g_prog.project.nfiles > 0 ? g_prog.project.nfiles : 1) *
      sizeof(*names));
  if (!labels || !files || !names) {
    free(labels);
    free(files);
    free(names);
    static const char *body[] = {"Not enough memory to list the labels."};
    gfx_window_alert("Labels", body, 1, "OK");
    return 0;
  }

  int k = 0;
  for (int row = 0; row < num_lines && k < nhere; row++) {
    extract_line(row);
    if (line_label(line_scratch, labels[k].name, MAX_LABEL_LEN)) {
      labels[k].line = row;
      labels[k].where = NULL;
      files[k++] = here;
    }
  }
  for (int f = 0; f < g_prog.project.nfiles; f++)
    program_file_name(f, names[f], sizeof(names[f]));
  for (int i = 0; i < g_prog.project.nsyms; i++) {
    const ProjectSymbol *sym = &g_prog.project.syms[i];
    if (sym->file == here)
      continue; /* the buffer said, with any unsaved edits */
    snprintf(labels[k].name, MAX_LABEL_LEN, "%s",
             project_symbol_name(&g_prog.project, i));
    labels[k].line = sym->line - 1;
    labels[k].where = names[sym->file];
    files[k++] = sym->file;
  }

  int sel = label_pick(labels, k, g_view.cursor_row);
  int moved = 0, other = 0, line = 0;
  char path[sizeof(g_doc.path)];
  if (sel >= 0 && !labels[sel].where) {
    jump_push();
    g_view.cursor_row = labels[sel].line;
    g_view.cursor_col = 0;
    cursor_sync_rowcol();
    scroll_to_cursor();
    moved = 1;
  } else if (sel >= 0) {
    other = 1;
    line = labels[sel].line + 1;
    snprintf(path, sizeof(path), "%s",
             project_path(&g_prog.project, files[sel]));
  }
  free(labels);
  free(files);
  free(names);

  return other ? program_open_at(path, line, 1) : moved;
}

/* ================================================================
 * Follow an INCLUDE
 *
 * The directive is read and its file resolved by the language's rules,
 * exactly as its build tool does, so the file opened here is the one that
 * gets built.
 * ================================================================ */


/* Open the file an INCLUDE line names - at the current error, when that error
   is shown on this line because it came through this INCLUDE.  Returns 1 when
   this was an include line, whether or not the file could be opened, so the
   caller knows the line was handled. */
static int editor_follow_include(void) {
  char operand[256];
  extract_line(g_view.cursor_row);
  if (lang_project(g_prog.lang)->include_operand(line_scratch, operand,
                                                 sizeof(operand)) == 0)
    return 0;

  if (g_diag.cur >= 0 && g_diag.cur < g_diag.nav_count && !g_diag.gap) {
    const Diag *d = &g_diag.items[g_diag.nav[g_diag.cur]];
    int line, col;
    if (d->line >= 1 &&
        report_locate(d, g_doc.path, &line, &col) == DIAG_AT_INCLUDE &&
        line == g_view.cursor_row + 1) {
      diag_jump_to_nav(g_diag.cur, 1);
      return 1;
    }
  }

  char path[1024];
  if (!lang_project(g_prog.lang)->resolve_include(g_doc.path, operand, path,
                                                  sizeof(path))) {
    static const char *body[] = {"That include path is too long to open."};
    gfx_window_alert("Follow Include", body, 1, "OK");
    return 1;
  }

  struct stat st;
  if (stat(path, &st) != 0) {
    char l1[sizeof(path) + 16]; /* the dialog clips it to the window */
    snprintf(l1, sizeof(l1), "Not found: %s", path);
    const char *body[] = {l1, "It is looked for next to this file,",
                          "under exactly the name written."};
    gfx_window_alert("Follow Include", body, 3, "OK");
    return 1;
  }

  if (g_doc.modified) {
    int choice = prompt_unsaved();
    if (choice == 1) {
      if (!editor_do_save())
        return 1; /* save failed or cancelled: stay put */
    } else if (choice == 0) {
      return 1;
    }
  }

  jump_push(); /* so Ctrl+Shift+Enter comes back to this line */
  if (!editor_switch_to(path))
    g_jumps.count--; /* still here, so there is nothing to come back from */
  return 1;
}

/* Copy the identifier the cursor sits on (or just after) into `out`.
   Returns its length, or 0 when the cursor is not on one. */
static int word_under_cursor(char *out, int outsz) {
  extract_line(g_view.cursor_row);
  const char *line = line_scratch;
  int len = (int)strlen(line);
  int col = g_view.cursor_col > len ? len : g_view.cursor_col;

  int ws = col;
  while (ws > 0 && lang_is_word_char(g_prog.lang, line[ws - 1]))
    ws--;
  int we = col;
  while (we < len && lang_is_word_char(g_prog.lang, line[we]))
    we++;

  int wlen = we - ws;
  if (wlen <= 0 || wlen >= outsz)
    return 0;
  memcpy(out, line + ws, (size_t)wlen);
  out[wlen] = '\0';
  return wlen;
}

/* Move to the definition of `name` - in the open file, else in another file of
   the program, which is opened - remembering where we came from.  Returns 1
   when moved, 0 when the program defines no such label, and -1 when it does
   but the move did not happen (the user chose to stay with unsaved edits). */
static int jump_to_label_named(const char *name) {
  int target = buffer_label_line(name);
  if (target >= 0) {
    jump_push();
    g_view.cursor_row = target;
    g_view.cursor_col = 0;
    cursor_sync_rowcol();
    scroll_to_cursor();
    return 1;
  }

  int f, line;
  if (!project_find_symbol(&g_prog.project, name,
                           project_find_file(&g_prog.project, g_doc.path), &f,
                           &line))
    return 0;
  char path[sizeof(g_doc.path)];
  snprintf(path, sizeof(path), "%s", project_path(&g_prog.project, f));
  return program_open_at(path, line, 1) ? 1 : -1;
}

/*
 * Go to the definition of a label (Ctrl+Enter).
 *
 * On a line the language says jumps somewhere (a branch instruction) the
 * target is what it jumps to, so the cursor can sit anywhere on the line -
 * that is how this has always worked.  Anywhere else the identifier under the
 * cursor is used, which makes the shortcut useful on an operand of any
 * instruction.
 */
void editor_jump_to_label(void) {
  if (!g_prog.lang->project) {
    not_offered();
    return;
  }

  /* An INCLUDE line refers to a file rather than a label, and following it is
     the same gesture, so Ctrl+Enter opens it. */
  if (editor_follow_include())
    return;

  char name[MAX_LABEL_LEN];
  const char *why[LANG_WHY_LINES] = {NULL};
  int found = LANG_JUMP_NONE;

  extract_line(g_view.cursor_row);
  if (g_prog.lang->jump_target)
    found = g_prog.lang->jump_target(line_scratch, name, sizeof(name), why);

  if (found == LANG_JUMP_WHY) {
    int n = 0;
    while (n < LANG_WHY_LINES && why[n])
      n++;
    gfx_window_alert("Go to Definition", why, n, "OK");
    return;
  }
  if (found == LANG_JUMP_NONE && word_under_cursor(name, sizeof(name)) == 0) {
    static const char *body[] = {"Place the cursor on a label name,",
                                 "or on a line that jumps to one."};
    gfx_window_alert("Go to Definition", body, 2, "OK");
    return;
  }

  if (jump_to_label_named(name) == 0) {
    char msg[128];
    snprintf(msg, sizeof(msg), "Label \"%s\" not found in this %s.", name,
             program_noun());
    const char *body[1] = {msg};
    gfx_window_alert("Label Not Found", body, 1, "OK");
  }
}

/* Step back to the position before the last jump (Ctrl+Shift+Enter), reopening
   the file it was in when the jump crossed into another one. */
void editor_jump_back(void) {
  if (g_jumps.count == 0) {
    snprintf(g_status.text, sizeof(g_status.text), " Nowhere to jump back to");
    return;
  }

  JumpMark mark = g_jumps.marks[g_jumps.count - 1];

  if (mark.path[0] && strcmp(mark.path, g_doc.path) != 0) {
    struct stat st;
    if (stat(mark.path, &st) != 0) {
      /* Gone since we left it; drop the mark rather than fail repeatedly. */
      g_jumps.count--;
      snprintf(g_status.text, sizeof(g_status.text), " %s is no longer there",
               report_base_name(mark.path));
      return;
    }
    if (g_doc.modified) {
      int choice = prompt_unsaved();
      if (choice == 1) {
        if (!editor_do_save())
          return; /* save failed or cancelled: keep the mark and stay */
      } else if (choice == 0) {
        return;
      }
    }
    if (!editor_switch_to(mark.path))
      return; /* keep the mark: the file may open once memory is freed */
  }

  g_jumps.count--; /* only consume the mark once the move is certain */
  int len = gb_len(&g_doc.buf);
  /* the file may have shrunk */
  g_view.cursor_pos = mark.pos > len ? len : mark.pos;
  cursor_sync_pos();
  scroll_to_cursor();
}

/* ================================================================
 * Find references
 *
 * Every mention of a label in the program, wherever it appears as a whole
 * identifier - branch targets, operands, EQU right-hand sides: the open file
 * from its buffer, the others from disk.  The rule is the language's,
 * case-sensitive and word-bounded like ARM's labels, so a label named "loop"
 * is found neither inside "loopback" nor as "LOOP".
 * ================================================================ */
#define MAX_REFS 256
/* Source lines have no fixed limit, so this is a pragmatic cap: far more than
   the window shows, scrollable, and the line itself is one Enter away. */
#define REF_ROW_LEN 176

typedef struct {
  int file; /* the program file it is in, or -1 for the open one */
  int line; /* 0-based */
  char row[REF_ROW_LEN];
} RefRow;

typedef struct {
  RefRow *rows;
  int n;
} RefList;

/* Add the row for line `line` (0-based) of program file `file` (-1: the open
   one), whose text is `text`.  Returns 0 once the list is full. */
static int refs_add(RefList *r, int file, int line, const char *text) {
  if (r->n == MAX_REFS)
    return 0;
  while (*text == ' ' || *text == '\t')
    text++; /* the code, not the indent */
  RefRow *row = &r->rows[r->n++];
  row->file = file;
  row->line = line;
  if (file < 0) {
    snprintf(row->row, REF_ROW_LEN, "Ln %-5d %s", line + 1, text);
  } else {
    char name[48];
    program_file_name(file, name, sizeof(name));
    snprintf(row->row, REF_ROW_LEN, "%s:%d  %s", name, line + 1, text);
  }
  return 1;
}

/* project_find_refs callback: its lines are 1-based. */
static int refs_add_from_file(void *ctx, int file, int line, const char *text) {
  return refs_add(ctx, file, line - 1, text);
}

/* List every mention of the label under the cursor in the program (Ctrl+U). */
void editor_find_refs(void) {
  if (!g_prog.lang->project) {
    not_offered();
    return;
  }

  char name[MAX_LABEL_LEN];
  if (word_under_cursor(name, sizeof(name)) == 0) {
    static const char *body[] = {"Place the cursor on a label name",
                                 "to list its references."};
    gfx_window_alert("Find References", body, 2, "OK");
    return;
  }

  /* Only for as long as the list is open. */
  RefList r = {malloc(MAX_REFS * sizeof(RefRow)), 0};
  const char **ptrs = malloc(MAX_REFS * sizeof(*ptrs));
  if (!r.rows || !ptrs) {
    free(r.rows);
    free(ptrs);
    static const char *body[] = {"Not enough memory to list them."};
    gfx_window_alert("Find References", body, 1, "OK");
    return;
  }

  for (int row = 0; row < num_lines; row++) {
    extract_line(row);
    if (lang_project(g_prog.lang)->mentions(line_scratch, name) &&
        !refs_add(&r, -1, row, line_scratch))
      break;
  }
  project_find_refs(&g_prog.project, name,
                    project_find_file(&g_prog.project, g_doc.path),
                    refs_add_from_file, &r);

  if (r.n == 0) {
    free(r.rows);
    free(ptrs);
    char msg[128];
    snprintf(msg, sizeof(msg), "No references to \"%s\" in this %s.", name,
             program_noun());
    const char *body[1] = {msg};
    gfx_window_alert("Find References", body, 1, "OK");
    return;
  }

  /* Pre-select the reference nearest the cursor, so the list opens where the
     user already is rather than at the top of the file. */
  int initial = 0;
  for (int i = 1; i < r.n && r.rows[i].file < 0; i++) {
    if (abs(r.rows[i].line - g_view.cursor_row) <
        abs(r.rows[initial].line - g_view.cursor_row))
      initial = i;
  }
  for (int i = 0; i < r.n; i++)
    ptrs[i] = r.rows[i].row;

  /* Sized for the longest label plus the suffix, so it is never truncated. */
  char title[MAX_LABEL_LEN + 48];
  snprintf(title, sizeof(title), "%s  (%d reference%s)", name, r.n,
           r.n == 1 ? "" : "s");

  int sel = list_pick(title, ptrs, NULL, r.n, initial,
                      "Enter:go  <>:scroll  Esc:close");
  int file = sel >= 0 ? r.rows[sel].file : -1;
  int line = sel >= 0 ? r.rows[sel].line : 0;
  char path[sizeof(g_doc.path)];
  if (file >= 0)
    snprintf(path, sizeof(path), "%s", project_path(&g_prog.project, file));
  free(r.rows);
  free(ptrs);
  if (sel < 0)
    return;

  if (file >= 0) {
    program_open_at(path, line + 1, 1);
    return;
  }
  jump_push();
  g_view.cursor_row = line;
  g_view.cursor_col = 0;
  cursor_sync_rowcol();
  scroll_to_cursor();
}
