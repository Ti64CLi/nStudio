/*
 * editor.c
 * Text editor for TI-Nspire CX / CX II (Ndless): opening a file, the main
 * loop, and reading the keys.
 *
 * Architecture
 * ------------
 * Text is stored in a gap buffer (gapbuf.c):
 *   [before_gap | ---gap--- | after_gap]
 * The cursor is always at the start of the gap.
 * A line-start table is rebuilt after every edit (cheap for files up to
 * a few thousand lines).
 *
 * The editor knows no language.  What depends on one - colouring, labels and
 * includes, the reference windows, building - it asks of the language of the
 * program being edited (lang.h), and a file no language claims is edited as
 * plain text, without any of that.  ARM assembly is the one language so far
 * (lang_arm.c).
 *
 * The editor is split into parts by what they do, sharing the state and the
 * functions declared in editor_int.h, which lists them.  This one turns keys
 * into actions and hands each to the part that does it.
 *
 * Modal dialogs that only show a list or a table - the character map, the
 * label and reference lists - live in editor_ui.c.  They return a selection
 * and know nothing about the buffer or the cursor, so acting on what they
 * return (and the read-only confirmation that implies) happens in the
 * editor.
 */

#include <string.h>

#include <libndls.h>

#include "editor_ui.h"
#include "gfx.h"
#include "editor_int.h"

static int act_needs_write(int act);

/* ================================================================
 * The editor's state (see editor_int.h)
 * ================================================================ */
Document g_doc;
View g_view = {.sel_anchor = 0};
Program g_prog = {.lang = &lang_plain};
Diagnostics g_diag = {.cur = -1};
StatusLine g_status;
JumpStack g_jumps;

/* ================================================================
 * Keyboard input
 *
 * A key becomes an action (ACT_*, editor_int.h).  The character key table
 * lives in gfx.c (shared with the input dialogs).
 * ================================================================ */

/* Whether an action counts as a buffer edit for undo-coalescing: a run of
   same-kind edits shares one undo group and any non-edit action ends the
   group (see the main loop).  This is intentionally broader than
   act_needs_write below - it also covers undo/redo and the pickers - because
   it is about grouping, not permission. */
static int act_is_edit(int act) {
  if (act > 0)
    return 1; /* printable character insert */
  switch (act) {
  case ACT_ENTER:
  case ACT_BS:
  case ACT_DEL:
  case ACT_BS_WORD:
  case ACT_DEL_WORD:
  case ACT_TAB:
  case ACT_UNTAB:
  case ACT_CUT:
  case ACT_PASTE:
  case ACT_UNDO:
  case ACT_REDO:
  case ACT_REPLACE:
  case ACT_CHARMAP:
  case ACT_CATALOG:
  case ACT_CATALOG2:
    return 1;
  default:
    return 0;
  }
}

/* Actions that unconditionally mutate the buffer and therefore require write
   permission up front (the read-only prompt).  Defined as the edit set minus
   two groups that must not prompt eagerly, so the two lists cannot drift:
     - undo/redo: no-ops when there is nothing to revert (and if there is, the
       edits that created it already enabled editing);
     - the char map / instruction / syscall pickers: view-only until something
       is chosen, so they gate at the actual point of insertion instead. */
static int act_needs_write(int act) {
  switch (act) {
  case ACT_UNDO:
  case ACT_REDO:
  case ACT_CHARMAP:
  case ACT_CATALOG:
  case ACT_CATALOG2:
    return 0;
  default:
    return act_is_edit(act);
  }
}

static GfxRepeat g_key_repeat = {ACT_NONE, 0};

static int poll_key(void) {
  int shift = isKeyPressed(KEY_NSPIRE_SHIFT);
  int ctrl = isKeyPressed(KEY_NSPIRE_CTRL);

  if (isKeyPressed(KEY_NSPIRE_ENTER)) {
    if (ctrl && shift)
      return ACT_JUMP_BACK;
    return ctrl ? ACT_JUMP_LABEL : ACT_ENTER;
  }
  if (isKeyPressed(KEY_NSPIRE_ESC))
    return ACT_ESC;
  if (isKeyPressed(KEY_NSPIRE_TAB))
    return shift ? ACT_UNTAB : ACT_TAB;

  if (isKeyPressed(KEY_NSPIRE_LEFT)) {
    if (shift && ctrl)
      return ACT_SEL_WORD_LEFT;
    if (shift)
      return ACT_SEL_LEFT;
    if (ctrl)
      return ACT_WORD_LEFT;
    return ACT_LEFT;
  }
  if (isKeyPressed(KEY_NSPIRE_RIGHT)) {
    if (shift && ctrl)
      return ACT_SEL_WORD_RIGHT;
    if (shift)
      return ACT_SEL_RIGHT;
    if (ctrl)
      return ACT_WORD_RIGHT;
    return ACT_RIGHT;
  }
  if (isKeyPressed(KEY_NSPIRE_UP)) {
    if (shift && ctrl)
      return ACT_SEL_FILE_TOP;
    if (shift)
      return ACT_SEL_UP;
    if (ctrl)
      return ACT_PGUP;
    return ACT_UP;
  }
  if (isKeyPressed(KEY_NSPIRE_DOWN)) {
    if (shift && ctrl)
      return ACT_SEL_FILE_BOT;
    if (shift)
      return ACT_SEL_DOWN;
    if (ctrl)
      return ACT_PGDN;
    return ACT_DOWN;
  }

  if (isKeyPressed(KEY_NSPIRE_HOME)) {
    if (shift)
      return ACT_SEL_HOME;
    if (ctrl)
      return ACT_FILE_TOP;
    return ACT_HOME;
  }
  if (isKeyPressed(KEY_NSPIRE_MENU) && ctrl)
    return ACT_FILE_BOT;

  /* The Nspire has no End key: Doc jumps to end of line. */
  if (isKeyPressed(KEY_NSPIRE_DOC)) {
    if (shift)
      return ACT_SEL_END;
    return ACT_END;
  }

  if (isKeyPressed(KEY_NSPIRE_DEL)) {
    if (ctrl && shift)
      return ACT_DEL_WORD;
    if (ctrl)
      return ACT_BS_WORD;
    if (shift)
      return ACT_DEL;
    return ACT_BS;
  }

  if (ctrl && isKeyPressed(KEY_NSPIRE_O))
    return ACT_OPEN;
  if (ctrl && !shift && isKeyPressed(KEY_NSPIRE_S))
    return ACT_SAVE;
  if (ctrl && shift && isKeyPressed(KEY_NSPIRE_S))
    return ACT_SAVE_AS;

  if (ctrl && isKeyPressed(KEY_NSPIRE_G))
    return ACT_GOTO_LINE;
  if (ctrl && isKeyPressed(KEY_NSPIRE_L))
    return ACT_GOTO_LABEL;

  if (ctrl && isKeyPressed(KEY_NSPIRE_CAT))
    return ACT_CHARMAP;
  if (ctrl && isKeyPressed(KEY_NSPIRE_Z))
    return ACT_UNDO;
  if (ctrl && isKeyPressed(KEY_NSPIRE_Y))
    return ACT_REDO;
  if (ctrl && isKeyPressed(KEY_NSPIRE_C))
    return ACT_COPY;
  if (ctrl && isKeyPressed(KEY_NSPIRE_X))
    return ACT_CUT;
  if (ctrl && isKeyPressed(KEY_NSPIRE_V))
    return ACT_PASTE;
  if (ctrl && isKeyPressed(KEY_NSPIRE_F))
    return ACT_SEARCH;
  if (ctrl && isKeyPressed(KEY_NSPIRE_H))
    return ACT_REPLACE;
  if (ctrl && isKeyPressed(KEY_NSPIRE_A))
    return ACT_SEL_ALL;
  if (ctrl && isKeyPressed(KEY_NSPIRE_B))
    return ACT_BUILD;
  if (ctrl && isKeyPressed(KEY_NSPIRE_N))
    return ACT_DIAG_NEXT;
  if (ctrl && isKeyPressed(KEY_NSPIRE_P))
    return ACT_DIAG_PREV;
  if (ctrl && isKeyPressed(KEY_NSPIRE_D))
    return ACT_DIAG_DETAIL;
  if (ctrl && isKeyPressed(KEY_NSPIRE_R))
    return ACT_RUN;
  if (ctrl && isKeyPressed(KEY_NSPIRE_U))
    return ACT_FIND_REFS;
  if (ctrl && isKeyPressed(KEY_NSPIRE_E))
    return ACT_DIAG_PANEL;
  if (ctrl && isKeyPressed(KEY_NSPIRE_TRIG))
    return ACT_HELP;

  if (isKeyPressed(KEY_NSPIRE_CAT)) {
    if (shift)
      return ACT_CATALOG2;
    return ACT_CATALOG;
  }

  for (int i = 0; i < gfx_char_keymap_size; i++) {
    if (!isKeyPressed(gfx_char_keymap[i].key))
      continue;
    if (ctrl)
      return gfx_char_keymap[i].ctrl ? (unsigned char)gfx_char_keymap[i].ctrl
                                     : ACT_NONE;
    if (shift)
      return (unsigned char)gfx_char_keymap[i].shifted;
    return (unsigned char)gfx_char_keymap[i].normal;
  }
  return ACT_NONE;
}

/* ================================================================
 * Unsaved-changes prompt
 * ================================================================ */
int prompt_unsaved(void) {
  static const char *body[] = {"This file has unsaved changes.",
                               "What would you like to do?"};
  int choice = gfx_window_confirm3("Unsaved Changes", body, 2, "Save",
                                   "Don't Save", "Cancel");
  if (choice == 0)
    return 1;
  if (choice == 1)
    return 2;
  return 0;
}

/* ================================================================
 * Key-repeat helper
 * ================================================================ */

/* Only text entry and cursor movement auto-repeat when a key is held;
   commands (save, undo, search, catalog, ...) fire once per press. */
static int action_is_repeatable(int act) {
  if (act > 0)
    return 1; /* printable character */
  switch (act) {
  case ACT_ENTER:
  case ACT_BS:
  case ACT_DEL:
  case ACT_TAB:
  case ACT_UNTAB:
  case ACT_LEFT:
  case ACT_RIGHT:
  case ACT_UP:
  case ACT_DOWN:
  case ACT_HOME:
  case ACT_END:
  case ACT_PGUP:
  case ACT_PGDN:
  case ACT_WORD_LEFT:
  case ACT_WORD_RIGHT:
  case ACT_SEL_LEFT:
  case ACT_SEL_RIGHT:
  case ACT_SEL_UP:
  case ACT_SEL_DOWN:
  case ACT_SEL_HOME:
  case ACT_SEL_END:
  case ACT_SEL_WORD_LEFT:
  case ACT_SEL_WORD_RIGHT:
    return 1;
  default:
    return 0;
  }
}

static int key_repeat_poll(void) {
  int act = poll_key();
  int one_shot = !action_is_repeatable(act);
  return gfx_repeat_gate(&g_key_repeat, act, ACT_NONE, one_shot);
}

/* ================================================================
 * Public entry point
 * ================================================================ */
int editor_open(const char *path) {
  if (path && path[0] != '\0') {
    strncpy(g_doc.path, path, sizeof(g_doc.path) - 1);
    g_doc.path[sizeof(g_doc.path) - 1] = '\0';
    int binary;
    if (load_file(g_doc.path, &g_doc.buf, &g_doc.crlf, &binary) ==
        GB_LOAD_FAILED) {
      gb_free(&g_doc.buf);
      load_failed_alert(g_doc.path);
      return 0;
    }
    rebuild_lines(&g_doc.buf);
    g_doc.readonly = binary;
  } else {
    g_doc.path[0] = '\0';
    gb_init(&g_doc.buf);
    rebuild_lines(&g_doc.buf);
    g_doc.readonly = 0;
  }

  g_doc.modified = 0;
  g_doc.saved = 0;
  g_gb_oom = 0;

  g_view.cursor_pos = 0;
  g_view.cursor_row = 0;
  g_view.cursor_col = 0;
  g_view.goal_col = 0;
  g_view.scroll_row = 0;
  g_view.scroll_col = 0;

  g_view.sel_anchor = SEL_NONE;
  g_view.sel_active = 0;
  undo_forget();
  /* A different buffer: whatever was built before says nothing about it. */
  g_prog.built_root[0] = '\0';
  g_prog.build_stale = 0;
  jump_stack_clear(); /* the trail belonged to the previous file */

  /* The file opened is the program: read what it includes, as the language
     that claims it does.  A language chosen in an earlier session is not. */
  project_close(&g_prog.project);
  g_prog.chosen = 0;
  program_follow();

  render_all();

  if (g_lines_truncated) {
    static const char *body[] = {
        "Not enough memory to index every line.",
        "Later lines are shown but cannot be",
        "navigated separately.  Save your work."};
    gfx_window_alert("Large File", body, 3, "OK");
  }

  while (any_key_pressed())
    msleep(20);

  int running = 1;

  while (running) {
    /* Plain Menu opens the menu bar; Ctrl+Menu is the jump-to-bottom
       shortcut handled by poll_key. */
    if (isKeyPressed(KEY_NSPIRE_MENU) && !isKeyPressed(KEY_NSPIRE_CTRL)) {
      int close = menu_run();
      if (close) {
        if (g_doc.modified) {
          int choice = prompt_unsaved();
          if (choice == 1) {
            if (editor_do_save())
              running = 0;
          } else if (choice == 2) {
            running = 0;
          }
        } else {
          running = 0;
        }
      }
      continue;
    }

    int act = key_repeat_poll();

    if (act == ACT_NONE) {
      if (status_scroll_step())
        gfx_flip();
      msleep(16);
      idle();
      continue;
    }

    /* Any keypress dismisses a transient status message (e.g. an assemble
       error note), restoring the normal status line.  Forgetting which one
       was shown makes the same message, set again, scroll from its start. */
    g_status.text[0] = '\0';
    g_status.shown[0] = '\0';

    /* Gate a mutating action on a read-only file behind a confirmation.
       Viewers (pickers) and no-op undo/redo are not gated here; the pickers
       prompt at the point they actually insert. */
    if (act_needs_write(act) && !editor_confirm_rw()) {
      render_all();
      continue;
    }

    /* Any non-edit action (movement, save, search...) ends the current
       undo-coalescing group. */
    if (!act_is_edit(act))
      undo_break();

    switch (act) {
    case ACT_ESC:
      if (g_doc.modified) {
        int choice = prompt_unsaved();
        if (choice == 1) { /* Save */
          if (editor_do_save())
            running = 0;
        } else if (choice == 2) { /* Discard */
          running = 0;
        }
      } else {
        running = 0;
      }
      break;

    case ACT_OPEN:
      editor_open_file();
      break;
    case ACT_SAVE:
      editor_do_save();
      break;
    case ACT_SAVE_AS:
      editor_save_as();
      break;

    case ACT_GOTO_LINE:
      editor_goto_line();
      break;
    case ACT_GOTO_LABEL:
      editor_label_browser();
      break;

    case ACT_ENTER:
      do_enter();
      break;
    case ACT_BS:
      do_backspace();
      break;
    case ACT_DEL:
      do_delete();
      break;
    case ACT_BS_WORD:
      do_bs_word();
      break;
    case ACT_DEL_WORD:
      do_del_word();
      break;
    case ACT_TAB:
      do_tab();
      break;
    case ACT_UNTAB:
      do_untab();
      break;
    case ACT_LEFT:
      do_left();
      break;
    case ACT_RIGHT:
      do_right();
      break;
    case ACT_UP:
      do_up();
      break;
    case ACT_DOWN:
      do_down();
      break;
    case ACT_HOME:
      do_home();
      break;
    case ACT_END:
      do_end();
      break;
    case ACT_PGUP:
      do_pgup();
      break;
    case ACT_PGDN:
      do_pgdn();
      break;
    case ACT_WORD_LEFT:
      do_word_left();
      break;
    case ACT_WORD_RIGHT:
      do_word_right();
      break;
    case ACT_FILE_TOP:
      do_file_top();
      break;
    case ACT_FILE_BOT:
      do_file_bot();
      break;
    case ACT_SEL_LEFT:
      do_sel_left();
      break;
    case ACT_SEL_RIGHT:
      do_sel_right();
      break;
    case ACT_SEL_UP:
      do_sel_up();
      break;
    case ACT_SEL_DOWN:
      do_sel_down();
      break;
    case ACT_SEL_HOME:
      do_sel_home();
      break;
    case ACT_SEL_END:
      do_sel_end();
      break;
    case ACT_SEL_WORD_LEFT:
      do_sel_word_left();
      break;
    case ACT_SEL_WORD_RIGHT:
      do_sel_word_right();
      break;
    case ACT_SEL_FILE_TOP:
      do_sel_file_top();
      break;
    case ACT_SEL_FILE_BOT:
      do_sel_file_bot();
      break;
    case ACT_COPY:
      clipboard_copy(0);
      break;
    case ACT_CUT:
      clipboard_copy(1);
      break;
    case ACT_PASTE:
      clipboard_paste();
      break;
    case ACT_SEL_ALL:
      do_select_all();
      break;
    case ACT_UNDO:
      do_undo();
      break;
    case ACT_REDO:
      do_redo();
      break;

    case ACT_SEARCH:
      editor_search();
      break;
    case ACT_REPLACE:
      editor_search_replace();
      break;

    case ACT_CHARMAP: {
      char picked = charmap_pick();
      if (picked && editor_confirm_rw())
        do_insert_char(picked);
      break;
    }

    case ACT_CATALOG:
      editor_catalog(0);
      break;
    case ACT_CATALOG2:
      editor_catalog(1);
      break;

    case ACT_JUMP_LABEL:
      editor_jump_to_label();
      break;
    case ACT_JUMP_BACK:
      editor_jump_back();
      break;
    case ACT_FIND_REFS:
      editor_find_refs();
      break;

    case ACT_HELP:
      editor_help();
      break;

    case ACT_BUILD:
      editor_build();
      break;
    case ACT_RUN:
      editor_run_build();
      break;
    case ACT_DIAG_NEXT:
      editor_diag_next();
      break;
    case ACT_DIAG_PREV:
      editor_diag_prev();
      break;
    case ACT_DIAG_DETAIL:
      editor_diag_detail();
      break;
    case ACT_DIAG_PANEL:
      editor_diag_panel();
      break;

    default:
      if (act > 0 && act < 128)
        editor_type_char((char)act);
      break;
    }

    if (g_gb_oom) {
      g_gb_oom = 0;
      static const char *body[] = {"Out of memory: the last edit was",
                                   "dropped.  Save your work now."};
      gfx_window_alert("Memory", body, 2, "OK");
    }

    /* Vertical moves keep the goal column; every other action (edits,
       horizontal moves, jumps) re-anchors it to the current column. */
    if (act != ACT_UP && act != ACT_DOWN && act != ACT_PGUP &&
        act != ACT_PGDN && act != ACT_SEL_UP && act != ACT_SEL_DOWN)
      g_view.goal_col = g_view.cursor_col;

    if (running) {
      scroll_to_cursor();
      render_all();
    }
  }

  gb_free(&g_doc.buf);
  lines_free();
  /* Release the undo/redo snapshots (up to 32 buffer copies) rather than
     holding them while the user is back in the main menu. */
  undo_forget();
  project_close(&g_prog.project);
  diag_nav_reset();
  return g_doc.saved;
}
