/*
 * editor_int.h
 * The editor's state and the functions its parts share.  Private to the
 * editor_*.c files; the rest of nStudio sees only editor.h.
 *
 * The editor is split by what each part does (see each file's head):
 *
 *   editor.c         opening a file, the main loop, reading the keys
 *   editor_view.c    drawing the text and the status line
 *   editor_edit.c    the cursor, selection, clipboard, undo and every edit
 *   editor_search.c  search, replace and Go to Line
 *   editor_files.c   loading and saving, and moving around the program:
 *                    files, labels, includes, references, the jump trail
 *   editor_build.c   building, and the errors a build reports
 *   editor_menu.c    the menu bar
 *
 * Its state is a handful of structs, one per concern, each a single instance
 * below that the parts use directly.  There is one document at a time; what
 * belongs to the text is in Document and what belongs to looking at it in
 * View, so that holding more than one later means holding more of these
 * rather than untangling them.
 */
#ifndef EDITOR_INT_H_INCLUDED
#define EDITOR_INT_H_INCLUDED

#include "buildreport.h"
#include "gapbuf.h"
#include "gfx.h"
#include "lang.h"
#include "project.h"

/* ================================================================
 * Layout
 * ================================================================ */
#define GUTTER_W 4
#define GUTTER_PX (GUTTER_W * GFX_CHAR_W + 2)
#define STATUS_H 10
#define EDIT_X GUTTER_PX
#define EDIT_Y 0
#define EDIT_W (GFX_W - EDIT_X)
#define EDIT_H (GFX_H - STATUS_H)
#define COLS_VIS (EDIT_W / GFX_CHAR_W)
#define ROWS_VIS (EDIT_H / GFX_FONT_H)

/* ================================================================
 * State
 * ================================================================ */

/* The text being edited, and the file it came from.  Its line table is
   gapbuf.c's (line_starts, num_lines). */
typedef struct {
  GapBuf buf;
  char path[512]; /* "" for a buffer never saved */
  int modified;
  int readonly; /* opened read-only: it holds binary data */
  int crlf;     /* 0 = LF line endings, 1 = CRLF (write \r\n) */
  int saved;    /* a save has succeeded since the editor opened: what
                   editor_open() returns */
} Document;

/* Where the user is in the text. */
#define SEL_NONE (-1)

typedef struct {
  int cursor_pos; /* offset of the cursor in the buffer */
  int cursor_row, cursor_col;
  /* Column the cursor tries to keep while moving vertically, so up/down
     across short lines does not permanently lose the horizontal position. */
  int goal_col;
  int scroll_row, scroll_col;
  /* The selection runs from sel_anchor to sel_active (either may be first);
     sel_anchor is SEL_NONE when there is none. */
  int sel_anchor, sel_active;
} View;

/* The program being edited: the file that was opened, every file it
   includes, and their labels (see project.h).  It follows the open file -
   see program_follow - so Ctrl+B builds its root, and labels and errors are
   found in all of its files, whichever of them is open. */
typedef struct {
  Project project;
  /* The language the program is written in, which its root's name decides
     (lang.h) unless the user chose it (Open As): every file it includes is
     read as that language too.  Plain text when no language claims the
     root.  Never NULL. */
  const Language *lang;
  int chosen; /* the user chose the language; it lasts as long as the
                 program does */
  /* The root of the last successful build, and whether a file of that
     program has been edited since, i.e. the built program no longer matches
     the source.  The calculator's filesystem does not report a usable
     modification time, so this - not the timestamps - is what makes the
     "older than the source" warning reliable.  It only tracks the current
     session: after opening a file we cannot know whether an existing build
     matches, so we start out not warning.  root_is_built says whether the
     current program is the one built, so that edits elsewhere do not
     count. */
  char built_root[512];
  int build_stale;
  int root_is_built;
} Program;

/* Diagnostics retained from the last build for next/previous-error
   navigation.  items holds the whole parsed batch, nav the navigation order
   over it (every diagnostic is in it, placed in the open file or not - see
   editor_load_diagnostics), and cur the current position within nav (-1 when
   none).  They belong to the program, so moving between its files keeps
   them; an edit drops only the edited file's (see diag_file_edited), so
   navigation can never jump to a line the diagnostics no longer describe.

   The batch is 150 KB, so it is allocated only from a build that reported
   something until the next reset: items is NULL whenever count is 0. */
typedef struct {
  Diag *items;
  int count;
  int nav[DIAG_MAX];
  int nav_count;
  int cur;
  /* Set when the current diagnostic was dropped: cur is then the one before
     the gap it left, so Ctrl+N and Ctrl+P each land on a neighbour. */
  int gap;
  /* How many errors and warnings the tool found in all, from its results
     report, which may be more than were retained; 0 when it did not say. */
  int total;
  /* Whether this visit to the open file has already dropped its
     diagnostics: only the first edit has anything to do. */
  int edit_done;
} Diagnostics;

/* One-line transient message shown in the status bar (e.g. the first build
   error after a jump); "" when none.  Dismissed on the next keypress.  A
   message wider than the screen scrolls back and forth so all of it can be
   read (see status_scroll_step): tick counts the steps since the message
   appeared, shown is the message they were counted for, and off is the shift
   it was last drawn at. */
typedef struct {
  char text[512];
  unsigned tick;
  char shown[512];
  int off;
} StatusLine;

/* The jump trail (Ctrl+Shift+Enter): places to come back to.  The file is
   recorded as well as the offset, so a jump that opened another file -
   following an INCLUDE - can be walked back just like one inside a single
   buffer. */
#define JUMP_STACK_MAX 16

typedef struct {
  char path[512];
  int pos;
} JumpMark;

typedef struct {
  JumpMark marks[JUMP_STACK_MAX];
  int count;
} JumpStack;

extern Document g_doc;
extern View g_view;
extern Program g_prog;
extern Diagnostics g_diag;
extern StatusLine g_status;
extern JumpStack g_jumps;

/* ================================================================
 * Shared between the parts
 * ================================================================ */

/* The kind of edit in progress, so that a run of edits of one kind is undone
   as one (see undo_checkpoint). */
typedef enum { UK_NONE, UK_INSERT, UK_DELETE, UK_OTHER } UndoKind;

/* What a key (poll_key, editor.c) or a menu entry (editor_menu.c) asks the
   editor to do: a printable character's own code, or one of these. */
#define ACT_NONE (-1)
#define ACT_ENTER (-2)
#define ACT_BS (-3)
#define ACT_DEL (-4)
#define ACT_LEFT (-5)
#define ACT_RIGHT (-6)
#define ACT_UP (-7)
#define ACT_DOWN (-8)
#define ACT_HOME (-9)
#define ACT_END (-10)
#define ACT_PGUP (-11)
#define ACT_PGDN (-12)
#define ACT_SAVE (-13)
#define ACT_ESC (-14)
#define ACT_TAB (-15)
#define ACT_CHARMAP (-16)
#define ACT_WORD_LEFT (-17)
#define ACT_WORD_RIGHT (-18)
#define ACT_FILE_TOP (-19)
#define ACT_FILE_BOT (-20)
#define ACT_CATALOG (-21)
#define ACT_JUMP_LABEL (-22)
/* Selection-extending movements */
#define ACT_SEL_LEFT (-23)
#define ACT_SEL_RIGHT (-24)
#define ACT_SEL_UP (-25)
#define ACT_SEL_DOWN (-26)
#define ACT_SEL_HOME (-27)
#define ACT_SEL_END (-28)
#define ACT_SEL_WORD_LEFT (-29)
#define ACT_SEL_WORD_RIGHT (-30)
#define ACT_SEL_FILE_TOP (-31)
#define ACT_SEL_FILE_BOT (-32)
/* Clipboard / undo / search */
#define ACT_COPY (-33)
#define ACT_CUT (-34)
#define ACT_PASTE (-35)
#define ACT_UNDO (-36)
#define ACT_REDO (-37)
#define ACT_SEARCH (-38)
#define ACT_REPLACE (-39)
#define ACT_SEL_ALL (-40)
#define ACT_HELP (-41)
#define ACT_OPEN (-42)
#define ACT_SAVE_AS (-43)
#define ACT_GOTO_LINE (-44)
#define ACT_GOTO_LABEL (-45)
#define ACT_BUILD (-46)
#define ACT_CATALOG2 (-47)
#define ACT_BS_WORD (-48)
#define ACT_DEL_WORD (-49)
#define ACT_UNTAB (-50)
#define ACT_DIAG_NEXT (-51)
#define ACT_DIAG_PREV (-52)
#define ACT_DIAG_DETAIL (-53)
#define ACT_RUN (-54)
#define ACT_JUMP_BACK (-55)
#define ACT_FIND_REFS (-56)
#define ACT_DIAG_PANEL (-57)

/* editor.c */
int prompt_unsaved(void);

/* editor_view.c */
int status_scroll_step(void);
void render_editor_core(void);
void render_all(void);
void not_offered(void);

/* editor_edit.c */
void cursor_sync_pos(void);
void cursor_sync_rowcol(void);
void scroll_to_cursor(void);
int editor_confirm_rw(void);
extern char *line_scratch;
void extract_line(int row);
int sel_lo(void);
int sel_hi(void);
int sel_active_flag(void);
void sel_clear(void);
void clipboard_copy(int cut);
void clipboard_paste(void);
void undo_forget(void);
void undo_break(void);
void do_undo(void);
void do_redo(void);
void undo_checkpoint(UndoKind kind);
void do_insert_char(char c);
void editor_type_char(char c);
void do_enter(void);
void do_backspace(void);
void do_delete(void);
void do_tab(void);
void do_untab(void);
void do_left(void);
void do_right(void);
void do_up(void);
void do_down(void);
void do_home(void);
void do_end(void);
void do_pgup(void);
void do_pgdn(void);
void do_word_left(void);
void do_word_right(void);
void do_bs_word(void);
void do_del_word(void);
void do_file_top(void);
void do_file_bot(void);
void do_sel_left(void);
void do_sel_right(void);
void do_sel_up(void);
void do_sel_down(void);
void do_sel_home(void);
void do_sel_end(void);
void do_sel_word_left(void);
void do_sel_word_right(void);
void do_sel_file_top(void);
void do_sel_file_bot(void);
void do_select_all(void);
void editor_catalog(int which);
void editor_help(void);

/* editor_search.c */
void editor_search(void);
void editor_search_replace(void);
void editor_goto_line(void);

/* editor_files.c */
void jump_push(void);
void jump_stack_clear(void);
GbLoadResult load_file(const char *path, GapBuf *g, int *crlf, int *binary);
int program_follow(void);
void load_failed_alert(const char *path);
void editor_open_file(void);
void editor_open_as(void);
int editor_save_as(void);
int editor_do_save(void);
int program_open_at(const char *path, int line, int col);
int editor_label_browser(void);
void editor_jump_to_label(void);
void editor_jump_back(void);
void editor_find_refs(void);

/* editor_build.c */
void diag_nav_reset(void);
void diag_file_edited(void);
void editor_goto_line_col(int line, int col);
void diag_jump_to_nav(int nav_pos, int may_open);
void editor_diag_next(void);
void editor_diag_prev(void);
void editor_diag_detail(void);
void editor_diag_panel(void);
const char *build_target(void);
void editor_build(void);
void editor_run_build(void);

/* editor_menu.c */
int menu_run(void);

#endif /* EDITOR_INT_H_INCLUDED */
