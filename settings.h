#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Named colour table (used by the colour picker)                     */
/* ------------------------------------------------------------------ */
typedef struct {
  const char *name;
  uint16_t value; /* RGB565 */
} NamedColour;

extern const NamedColour g_palette[];
extern const int g_palette_size;

/* ------------------------------------------------------------------ */
/* Syntax colours, one per role a character can have (LangRole, lang.h) */
/* ------------------------------------------------------------------ */
typedef struct {
  int keyword;   /* instruction or statement words */
  int builtin;   /* registers, or other names built into the language */
  int number;    /* numeric literals */
  int label;     /* the name a line defines */
  int comment;   /* comments */
  int directive; /* directives to the build tool */
  int string;    /* string literals */
  int text;      /* everything else */
  /* Brackets are coloured by nesting depth so a matching pair shares a colour;
     the cycle repeats past the third level.  The defaults reproduce what the
     depths borrowed before they were configurable: built-in, number and
     directive colours. */
  int bracket1; /* outermost depth         */
  int bracket2;
  int bracket3;
} SyntaxColours;

/* ------------------------------------------------------------------ */
/* Settings a language declares                                       */
/* ------------------------------------------------------------------ */

/* Longest text a declared setting holds, its NUL included. */
#define SETTING_TEXT_MAX 256
/* How many declared settings there can be, every language together. */
#define SETTINGS_DECLARED_MAX 16

typedef enum {
  SETTING_TEXT,  /* free text, edited in a window */
  SETTING_CHOICE /* one of a few named choices */
} SettingKind;

/*
 * One setting a language keeps in the configuration file and shows in
 * Preferences, under the language's name.  The values live in g_settings, so
 * Preferences can compare, apply and restore them with everything else.
 */
typedef struct {
  const char *key;   /* in the configuration file; a new language prefixes
                        its keys with its own name, so none can clash */
  const char *label; /* in Preferences, e.g. "Extension:" */
  SettingKind kind;

  /* SETTING_TEXT */
  const char *def;    /* the default */
  int maxlen;         /* longest value, below SETTING_TEXT_MAX */
  const char *prompt; /* the edit window's title */
  const char *find;   /* a file name Preferences offers to search
                         /documents for, to fill the value with its path;
                         NULL for none */
  const char *find_label; /* that offer's button */

  /* SETTING_CHOICE */
  const char *const *choices;
  int nchoices;
  int def_choice;
} SettingDef;

/* A declared setting's value: its text, or its choice. */
typedef struct {
  char text[SETTING_TEXT_MAX];
  int choice;
} SettingValue;

/* ------------------------------------------------------------------ */
/* Master Configuration Struct                                        */
/* ------------------------------------------------------------------ */
typedef struct {
  int tab_width;
  int auto_indent;
  int syntax_highlight;
  char last_dir[256]; /* Directory the file browser last visited; shared with
                         the other programs that read this file */
  int error_list;     /* list the errors when a build fails, before working
                         through them (they stay a Ctrl+E away either way) */

  /* 0 = Dark, 1 = Light, 2 = Custom */
  int theme;

  int ui_bg;
  int ui_fg;
  int ui_border_light;
  int ui_border_dark;
  int ui_title_bg;
  int ui_title_fg;
  int ui_accent;
  int ui_accent_text;
  int ui_item_bg; /* Window shade / Gutters / Current line highlight */

  SyntaxColours syn;

  /* The declared settings' values, in the order they were declared. */
  SettingValue declared[SETTINGS_DECLARED_MAX];
} NStudioSettings;

extern NStudioSettings g_settings;

/* ------------------------------------------------------------------ */
/* API                                                                */
/* ------------------------------------------------------------------ */
void settings_defaults(NStudioSettings *s);
void settings_theme_light(NStudioSettings *s);
void settings_theme_dark(NStudioSettings *s);

void settings_load(void);
void settings_save(void);

/*
 * Declare `n` settings under the heading `title` (a language's name).  Done
 * once at startup, before settings_load(), so their keys are read; the values
 * start at the defaults.  Declaring the same table twice does nothing.
 */
void settings_declare(const char *title, const SettingDef *defs, int n);

/* A declared setting's value: a writable buffer of SETTING_TEXT_MAX bytes, or
   the index of its choice.  An undeclared one reads as "" and 0. */
char *settings_text(const SettingDef *def);
int *settings_choice(const SettingDef *def);

/*
 * Remember the directory the file browser should reopen at next time, and
 * persist it (shared with the other programs that read this file).
 * settings_set_last_dir stores a directory path; settings_remember_file_dir
 * takes a file path and stores its parent directory. Both persist only when
 * the value actually changes, so repeated opens in the same folder do not
 * rewrite the config.
 */
void settings_set_last_dir(const char *dir);
void settings_remember_file_dir(const char *filepath);

uint16_t settings_col(int idx);
void settings_apply_theme(void); /* Pushes g_settings out to g_default_theme */

/*
 * Opens the settings UI window.
 * Blocks until the user closes or applies the settings.
 */
void settings_ui_open(void);

#endif /* SETTINGS_H */
