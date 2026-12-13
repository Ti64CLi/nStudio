/*
 * lang.h
 * What the editor asks of a language.
 *
 * The editor itself knows no language: everything that depends on one - which
 * files are written in it, how a line is coloured, what a line includes or
 * defines, what the reference windows show, how a program is built - it asks
 * through the Language of the program being edited.  A member a language
 * leaves NULL is something it does not offer, and the editor then has no such
 * command; a file no language claims is plain text, which offers none of them.
 *
 * ARM assembly (lang_arm.c) is the one language so far, compiled in.  The
 * interface is what a language described by a data file will be loaded into.
 */
#ifndef LANG_H_INCLUDED
#define LANG_H_INCLUDED

#include <stddef.h>

#include "project.h"
#include "settings.h"

/* What a character of a line is, for colouring: one per character.  The
   colours themselves are the theme's (Preferences). */
typedef enum {
  LANG_TEXT,      /* nothing in particular; brackets are coloured by depth */
  LANG_KEYWORD,   /* an instruction or statement word */
  LANG_BUILTIN,   /* a register, or another name built into the language */
  LANG_NUMBER,
  LANG_LABEL,     /* the name a line defines */
  LANG_COMMENT,
  LANG_DIRECTIVE,
  LANG_STRING
} LangRole;

/* A reference window: it runs itself and returns the text to insert at the
   cursor, valid until it is next shown, or NULL when nothing was chosen. */
typedef struct {
  const char *label; /* what the menu calls it */
  const char *(*pick)(void);
} LangCatalog;

/* A kind of program the build tool can make. */
typedef struct {
  const char *id;   /* what the tool is told, e.g. "zehn" */
  const char *name; /* what the user is shown, e.g. "Zehn" */
} LangFormat;

/* Where the build tool is told to write its results report, for nStudio to
   read back (see buildreport.h for the contract).  Lives in the shared Ndless
   config directory, which already holds nstudio.cfg. */
#ifndef LANG_REPORT_FILE /* overridable, so the host tests use a scratch file */
#define LANG_REPORT_FILE "/documents/ndless/nstudio_diag.json"
#endif

/* How a program in the language is built: by running a tool that writes a
   results report. */
typedef struct {
  /* The command's name in its four forms, for menus and messages:
     "Assemble", "Assembling", "Assembled", "Assembly". */
  const char *verb, *doing, *done, *noun;
  const char *tool; /* the tool's name, as messages show it */

  /* Where the user says the tool is; "" when they have not said. */
  const char *(*tool_path)(void);

  /* The formats it can build - none when there is no choice to make - and
     the one Preferences picked: an index into them, or -1 to ask each time,
     showing `format_help`. */
  const LangFormat *formats;
  int nformats;
  int (*format)(void);
  const char *const *format_help;
  int nformat_help;

  /* The arguments to run the tool with (as nl_exec takes them: without the
     program's own name) to build `src` in `format` (an id, or NULL), writing
     its report to `report`; `fb` is the editor's screen, for a tool that
     draws over it.  Returns their number and points *argv at them, valid
     until the next call; 0 when `src` cannot be passed (too long a path). */
  int (*command)(const char *src, const char *format, const char *report,
                 const void *fb, char ***argv);

  /* Where the tool puts the program it builds from `src`, when it has not
     been run to say.  Returns 0 when there is no such path. */
  int (*output_path)(const char *src, char *out, size_t outsz);

  /* Appended to "No report from <tool>" when the tool ran and left none, to
     say what that usually means; or NULL. */
  const char *no_report_note;
} LangBuild;

/* jump_target()'s answers. */
enum {
  LANG_JUMP_NONE, /* the line names no target: use the word under the cursor */
  LANG_JUMP_NAME, /* the line jumps to the name copied out */
  LANG_JUMP_WHY   /* it jumps, but not to a name: `why` says so */
};
#define LANG_WHY_LINES 2

typedef struct Language {
  const char *name; /* e.g. "ARM assembly" */

  /* Is the file at `path` written in this language, going by its name? */
  int (*claims)(const char *path);

  /* The extension to give a file saved under a name without one, e.g. "c"
     for "prog.c.tns"; NULL or "" for none, which gives just ".tns". */
  const char *(*extension)(void);

  /* What a word is made of besides letters and digits, e.g. "_": for moving
     by words, and for the word under the cursor.  NULL for "_". */
  const char *word_chars;

  /* Its own settings, shown in Preferences under its name (settings.h). */
  const SettingDef *settings;
  int nsettings;

  /* Colouring.  classify() fills roles[0..len) with the LangRole of each
     character of `line`.  hint() writes a short note to show after the line
     (the name of the syscall it makes, say) and returns its length, 0 for
     none. */
  void (*classify)(const char *line, int len, unsigned char *roles);
  int (*hint)(const char *line, int len, char *out, int outsz);

  /* What a line includes, defines and mentions (project.h).  NULL when the
     language has no such things: no program index, labels or references. */
  const ProjectLang *project;

  /* The name `line` jumps to wherever the cursor is on it (a branch's
     operand): one of LANG_JUMP_*.  LANG_JUMP_NAME copies the name into `out`
     (cut to fit); LANG_JUMP_WHY sets up to LANG_WHY_LINES lines of `why`,
     NULL for those unused. */
  int (*jump_target)(const char *line, char *out, int outsz,
                     const char *why[LANG_WHY_LINES]);

  /* Reference windows: the first on the Catalog key, the second on
     Shift+Catalog. */
  const LangCatalog *catalogs;
  int ncatalogs;

  /* Help on what the cursor is on, at column `col` of `line`: shows its own
     window, or says there is none for it.  `help_label` names the command. */
  const char *help_label;
  void (*help)(const char *line, int len, int col);

  /* How to build a program; NULL when nothing builds this language. */
  const LangBuild *build;
} Language;

/* Plain text: what a file no language claims is.  Offers nothing. */
extern const Language lang_plain;

/* The language of the file at `path`, by its name: the first that claims it,
   else lang_plain.  Never NULL. */
const Language *lang_for_path(const char *path);

/* The language of a buffer that has no name yet. */
const Language *lang_default(void);

/* Every language, plain text last: for choosing one by hand. */
int lang_count(void);
const Language *lang_at(int i);

/* Is a file of this name written in a language nStudio knows? */
int lang_is_source(const char *path);

/* Is `c` part of a word in `lang` (lang->word_chars)? */
int lang_is_word_char(const Language *lang, char c);

/* Declare every language's settings (settings_declare), once at startup,
   before the settings are loaded. */
void lang_declare_settings(void);

/* `lang`'s reading of a program's files for the project index: its own, or
   one that finds nothing in them when it has none. */
const ProjectLang *lang_project(const Language *lang);

#endif /* LANG_H_INCLUDED */
