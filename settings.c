#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "browser.h"
#include "fileio.h"
#include "gfx.h"
#include "settings.h"

/* Shared with the assembler, which reads and writes it too.  Overridable so
   the host tests can use a scratch file. */
#ifndef SETTINGS_FILE
#define SETTINGS_FILE "/documents/ndless/nstudio.cfg"
#endif

/* The file browser's last directory, under the name both programs use. */
#define LAST_DIR_KEY "nasm_last_dir"

/* ================================================================
 * Colour palette
 * All configurable colours are chosen from this list.
 * ================================================================ */
const NamedColour g_palette[] = {{"Black", GFX_COL_BLACK},
                                 {"Dark Grey", 0x2104u},
                                 {"Mid Grey", 0x4208u},
                                 {"Grey", GFX_COL_GREY},
                                 {"Light Grey", GFX_COL_LIGHT_GREY},
                                 {"White", GFX_COL_WHITE},
                                 {"Dark Blue", GFX_COL_DARK_BLUE},
                                 {"Blue", 0x001Fu},
                                 {"Light Blue", 0x567Fu},
                                 {"Cyan", 0x07FFu},
                                 {"Teal", 0x03EFu},
                                 {"Dark Green", 0x0320u},
                                 {"Green", GFX_COL_GREEN},
                                 {"Light Green", 0x47E0u},
                                 {"Yellow", 0xFFE0u},
                                 {"Amber", 0xFD00u},
                                 {"Orange", GFX_COL_ORANGE},
                                 {"Red", GFX_COL_RED},
                                 {"Pink", 0xFC1Fu},
                                 {"Magenta", 0xF81Fu},
                                 {"Purple", 0x801Fu},
                                 {"Dim BG", 0x0861u}};

const int g_palette_size = sizeof(g_palette) / sizeof(NamedColour);
NStudioSettings g_settings;

uint16_t settings_col(int idx) {
  if (idx < 0 || idx >= g_palette_size)
    return 0;
  return g_palette[idx].value;
}

void settings_apply_theme(void) {
  g_default_theme.bg = settings_col(g_settings.ui_bg);
  g_default_theme.fg = settings_col(g_settings.ui_fg);
  g_default_theme.border_light = settings_col(g_settings.ui_border_light);
  g_default_theme.border_dark = settings_col(g_settings.ui_border_dark);
  g_default_theme.title_bg = settings_col(g_settings.ui_title_bg);
  g_default_theme.title_fg = settings_col(g_settings.ui_title_fg);
  g_default_theme.accent = settings_col(g_settings.ui_accent);
  g_default_theme.accent_text = settings_col(g_settings.ui_accent_text);
  g_default_theme.item_bg = settings_col(g_settings.ui_item_bg);
}

/* ================================================================
 * Declared settings
 * Each language declares its own (settings_declare); they are kept here in
 * the order they came, under the language's name.
 * ================================================================ */

static struct {
  const char *title;     /* the heading they are shown under */
  const SettingDef *def; /* what the setting is */
} g_declared[SETTINGS_DECLARED_MAX];
static int g_ndeclared;

static void declared_default(NStudioSettings *s, int i) {
  const SettingDef *d = g_declared[i].def;
  SettingValue *v = &s->declared[i];
  memset(v, 0, sizeof(*v));
  if (d->kind == SETTING_TEXT && d->def)
    strncpy(v->text, d->def, sizeof(v->text) - 1);
  else
    v->choice = d->def_choice;
}

static void declared_defaults(NStudioSettings *s) {
  memset(s->declared, 0, sizeof(s->declared));
  for (int i = 0; i < g_ndeclared; i++)
    declared_default(s, i);
}

void settings_declare(const char *title, const SettingDef *defs, int n) {
  for (int i = 0; i < g_ndeclared; i++)
    if (g_declared[i].def == defs)
      return; /* already declared */
  for (int i = 0; i < n && g_ndeclared < SETTINGS_DECLARED_MAX; i++) {
    g_declared[g_ndeclared].title = title;
    g_declared[g_ndeclared].def = &defs[i];
    declared_default(&g_settings, g_ndeclared);
    g_ndeclared++;
  }
}

static int declared_index(const SettingDef *def) {
  for (int i = 0; i < g_ndeclared; i++)
    if (g_declared[i].def == def)
      return i;
  return -1;
}

static int declared_by_key(const char *key) {
  for (int i = 0; i < g_ndeclared; i++)
    if (!strcmp(g_declared[i].def->key, key))
      return i;
  return -1;
}

char *settings_text(const SettingDef *def) {
  static char none[SETTING_TEXT_MAX];
  int i = declared_index(def);
  if (i < 0) {
    none[0] = '\0';
    return none;
  }
  return g_settings.declared[i].text;
}

int *settings_choice(const SettingDef *def) {
  static int none;
  int i = declared_index(def);
  if (i < 0) {
    none = 0;
    return &none;
  }
  return &g_settings.declared[i].choice;
}

void settings_defaults(NStudioSettings *s) {
  s->tab_width = 4;
  s->auto_indent = 1;
  s->syntax_highlight = 1;
  strncpy(s->last_dir, "/documents", sizeof(s->last_dir) - 1);
  s->last_dir[sizeof(s->last_dir) - 1] = '\0';
  s->error_list = 1;
  declared_defaults(s);
  settings_theme_dark(s);
}

void settings_theme_dark(NStudioSettings *s) {
  s->theme = 0;
  s->ui_bg = 0;
  s->ui_fg = 5;
  s->ui_border_light = 4;
  s->ui_border_dark = 6;
  s->ui_title_bg = 6;
  s->ui_title_fg = 5;
  s->ui_accent = 12;
  s->ui_accent_text = 0;
  s->ui_item_bg = 1;

  s->syn.keyword = 9;
  s->syn.builtin = 12;
  s->syn.number = 16;
  s->syn.label = 14;
  s->syn.comment = 3;
  s->syn.directive = 19;
  s->syn.string = 16;
  s->syn.text = 5;
  s->syn.bracket1 = 12; /* same hues the depths used before they were */
  s->syn.bracket2 = 16; /* configurable: built-in, number, directive */
  s->syn.bracket3 = 19;
}

void settings_theme_light(NStudioSettings *s) {
  s->theme = 1;
  s->ui_bg = 5;
  s->ui_fg = 0;
  s->ui_border_light = 3;
  s->ui_border_dark = 1;
  s->ui_title_bg = 4;
  s->ui_title_fg = 0;
  s->ui_accent = 12;
  s->ui_accent_text = 5;
  s->ui_item_bg = 4;

  s->syn.keyword = 6;
  s->syn.builtin = 11;
  s->syn.number = 15;
  s->syn.label = 17;
  s->syn.comment = 3;
  s->syn.directive = 20;
  s->syn.string = 15;
  s->syn.text = 0;
  s->syn.bracket1 = 11;
  s->syn.bracket2 = 15;
  s->syn.bracket3 = 20;
}

/* Config lines whose keys nStudio does not manage are preserved verbatim and
   written back on save, so keys owned by another program sharing this file
   are never dropped on a round trip.  (The last directory's key IS managed -
   see last_dir - so both keep it in sync rather than merely preserving it.) */
static char g_extra_config[1024];
static int g_extra_len;

static int is_known_key(const char *k) {
  static const char *keys[] = {
      "tab_width",   "auto_indent",     "syntax_highlight",
      "theme",       "ui_bg",
      "ui_fg",       "ui_border_light", "ui_border_dark",
      "ui_title_bg", "ui_title_fg",     "ui_accent",
      "ui_accent_text", "ui_item_bg",   "syn_mnem",
      "syn_reg",     "syn_imm",         "syn_label",
      "syn_comment", "syn_directive",   "syn_string",
      "syn_normal",  "syn_bracket1",    "syn_bracket2",
      "syn_bracket3", LAST_DIR_KEY,     "error_list", NULL};
  for (int i = 0; keys[i]; i++)
    if (!strcmp(k, keys[i]))
      return 1;
  return declared_by_key(k) >= 0;
}

static int clampi(int v, int lo, int hi) {
  if (v < lo)
    return lo;
  if (v > hi)
    return hi;
  return v;
}

/* Clamp every palette index to a valid entry and other numeric fields
   to their supported range, so a hand-edited or corrupt config cannot
   drive out-of-bounds reads in the colour picker. */
static void settings_validate(NStudioSettings *s) {
  int maxc = g_palette_size - 1;
  s->tab_width = clampi(s->tab_width, 1, 8);
  s->auto_indent = s->auto_indent ? 1 : 0;
  s->syntax_highlight = s->syntax_highlight ? 1 : 0;
  s->error_list = s->error_list ? 1 : 0;
  s->theme = clampi(s->theme, 0, 2);
  s->ui_bg = clampi(s->ui_bg, 0, maxc);
  s->ui_fg = clampi(s->ui_fg, 0, maxc);
  s->ui_border_light = clampi(s->ui_border_light, 0, maxc);
  s->ui_border_dark = clampi(s->ui_border_dark, 0, maxc);
  s->ui_title_bg = clampi(s->ui_title_bg, 0, maxc);
  s->ui_title_fg = clampi(s->ui_title_fg, 0, maxc);
  s->ui_accent = clampi(s->ui_accent, 0, maxc);
  s->ui_accent_text = clampi(s->ui_accent_text, 0, maxc);
  s->ui_item_bg = clampi(s->ui_item_bg, 0, maxc);
  s->syn.keyword = clampi(s->syn.keyword, 0, maxc);
  s->syn.builtin = clampi(s->syn.builtin, 0, maxc);
  s->syn.number = clampi(s->syn.number, 0, maxc);
  s->syn.label = clampi(s->syn.label, 0, maxc);
  s->syn.comment = clampi(s->syn.comment, 0, maxc);
  s->syn.directive = clampi(s->syn.directive, 0, maxc);
  s->syn.string = clampi(s->syn.string, 0, maxc);
  s->syn.text = clampi(s->syn.text, 0, maxc);
  s->syn.bracket1 = clampi(s->syn.bracket1, 0, maxc);
  s->syn.bracket2 = clampi(s->syn.bracket2, 0, maxc);
  s->syn.bracket3 = clampi(s->syn.bracket3, 0, maxc);

  for (int i = 0; i < g_ndeclared; i++) {
    const SettingDef *d = g_declared[i].def;
    SettingValue *v = &s->declared[i];
    if (d->kind == SETTING_CHOICE)
      v->choice = clampi(v->choice, 0, d->nchoices - 1);
    v->text[sizeof(v->text) - 1] = '\0';
  }
}

/* strncpy that always NUL-terminates. */
static void copy_str(char *dst, const char *src, int dstsz) {
  int n = dstsz - 1;
  strncpy(dst, src, n);
  dst[n] = '\0';
}

void settings_load(void) {
  settings_defaults(&g_settings);
  g_extra_config[0] = '\0';
  g_extra_len = 0;

  /* Which bracket-depth colours the file actually carried.  A config written
     before they existed has none, and must keep looking the way it did. */
  int saw_bracket[3] = {0, 0, 0};

  FILE *f = fopen(SETTINGS_FILE, "r");
  if (f) {
    char line[256], k[64], v[192];
    while (fgets(line, sizeof(line), f)) {
      /* Strip trailing newline/CR */
      int ll = (int)strlen(line);
      while (ll > 0 && (line[ll - 1] == '\n' || line[ll - 1] == '\r'))
        line[--ll] = '\0';

      /* Split on first '=' only, preserving spaces in value */
      char *eq = strchr(line, '=');
      if (!eq)
        continue;
      int klen = (int)(eq - line);
      if (klen <= 0 || klen >= 64)
        continue;
      strncpy(k, line, klen);
      k[klen] = '\0';
      copy_str(v, eq + 1, sizeof(v));

      if (!is_known_key(k)) {
        /* Preserve foreign keys, so another program's settings survive. */
        int need = ll + 1;
        if (g_extra_len + need < (int)sizeof(g_extra_config)) {
          memcpy(g_extra_config + g_extra_len, line, ll);
          g_extra_len += ll;
          g_extra_config[g_extra_len++] = '\n';
          g_extra_config[g_extra_len] = '\0';
        }
        continue;
      }

      int vi = atoi(v);
      if (!strcmp(k, "tab_width"))
        g_settings.tab_width = vi;
      else if (!strcmp(k, "auto_indent"))
        g_settings.auto_indent = vi;
      else if (!strcmp(k, "syntax_highlight"))
        g_settings.syntax_highlight = vi;
      else if (!strcmp(k, "theme"))
        g_settings.theme = vi;
      else if (!strcmp(k, "ui_bg"))
        g_settings.ui_bg = vi;
      else if (!strcmp(k, "ui_fg"))
        g_settings.ui_fg = vi;
      else if (!strcmp(k, "ui_border_light"))
        g_settings.ui_border_light = vi;
      else if (!strcmp(k, "ui_border_dark"))
        g_settings.ui_border_dark = vi;
      else if (!strcmp(k, "ui_title_bg"))
        g_settings.ui_title_bg = vi;
      else if (!strcmp(k, "ui_title_fg"))
        g_settings.ui_title_fg = vi;
      else if (!strcmp(k, "ui_accent"))
        g_settings.ui_accent = vi;
      else if (!strcmp(k, "ui_accent_text"))
        g_settings.ui_accent_text = vi;
      else if (!strcmp(k, "ui_item_bg"))
        g_settings.ui_item_bg = vi;
      else if (!strcmp(k, "syn_mnem"))
        g_settings.syn.keyword = vi;
      else if (!strcmp(k, "syn_reg"))
        g_settings.syn.builtin = vi;
      else if (!strcmp(k, "syn_imm"))
        g_settings.syn.number = vi;
      else if (!strcmp(k, "syn_label"))
        g_settings.syn.label = vi;
      else if (!strcmp(k, "syn_comment"))
        g_settings.syn.comment = vi;
      else if (!strcmp(k, "syn_directive"))
        g_settings.syn.directive = vi;
      else if (!strcmp(k, "syn_string"))
        g_settings.syn.string = vi;
      else if (!strcmp(k, "syn_normal"))
        g_settings.syn.text = vi;
      else if (!strcmp(k, "syn_bracket1")) {
        g_settings.syn.bracket1 = vi;
        saw_bracket[0] = 1;
      } else if (!strcmp(k, "syn_bracket2")) {
        g_settings.syn.bracket2 = vi;
        saw_bracket[1] = 1;
      } else if (!strcmp(k, "syn_bracket3")) {
        g_settings.syn.bracket3 = vi;
        saw_bracket[2] = 1;
      }
      else if (!strcmp(k, LAST_DIR_KEY))
        copy_str(g_settings.last_dir, v, sizeof(g_settings.last_dir));
      else if (!strcmp(k, "error_list"))
        g_settings.error_list = vi;
      else {
        int i = declared_by_key(k);
        if (i < 0)
          continue;
        if (g_declared[i].def->kind == SETTING_TEXT)
          copy_str(g_settings.declared[i].text, v, SETTING_TEXT_MAX);
        else
          g_settings.declared[i].choice = vi;
      }
    }
    fclose(f);
  }

  /* Bracket depths used to borrow the built-in, number and directive
     colours.  When a config predates the dedicated settings, inherit those, so
     a custom theme keeps exactly the bracket colours it had rather than
     picking up the built-in defaults. */
  if (!saw_bracket[0])
    g_settings.syn.bracket1 = g_settings.syn.builtin;
  if (!saw_bracket[1])
    g_settings.syn.bracket2 = g_settings.syn.number;
  if (!saw_bracket[2])
    g_settings.syn.bracket3 = g_settings.syn.directive;

  /* Lock in preset palettes to prevent visual tearing if user changes theme
   * setting */
  if (g_settings.theme == 0)
    settings_theme_dark(&g_settings);
  else if (g_settings.theme == 1)
    settings_theme_light(&g_settings);

  settings_validate(&g_settings);
  settings_apply_theme();
}

/* Writer for write_file_atomic: emit every managed key, then re-emit any keys
   owned by another tool sharing this file, untouched.  A failed fprintf/fwrite
   sets the stream error indicator, which write_file_atomic() checks via
   ferror(), so returning 1 here still yields an all-or-nothing save. */
static int settings_writer(FILE *f, void *ctx) {
  (void)ctx;
  fprintf(f, "tab_width=%d\n", g_settings.tab_width);
  fprintf(f, "auto_indent=%d\n", g_settings.auto_indent);
  fprintf(f, "syntax_highlight=%d\n", g_settings.syntax_highlight);
  fprintf(f, "theme=%d\n", g_settings.theme);

  fprintf(f, "ui_bg=%d\n", g_settings.ui_bg);
  fprintf(f, "ui_fg=%d\n", g_settings.ui_fg);
  fprintf(f, "ui_border_light=%d\n", g_settings.ui_border_light);
  fprintf(f, "ui_border_dark=%d\n", g_settings.ui_border_dark);
  fprintf(f, "ui_title_bg=%d\n", g_settings.ui_title_bg);
  fprintf(f, "ui_title_fg=%d\n", g_settings.ui_title_fg);
  fprintf(f, "ui_accent=%d\n", g_settings.ui_accent);
  fprintf(f, "ui_accent_text=%d\n", g_settings.ui_accent_text);
  fprintf(f, "ui_item_bg=%d\n", g_settings.ui_item_bg);

  fprintf(f, "syn_mnem=%d\n", g_settings.syn.keyword);
  fprintf(f, "syn_reg=%d\n", g_settings.syn.builtin);
  fprintf(f, "syn_imm=%d\n", g_settings.syn.number);
  fprintf(f, "syn_label=%d\n", g_settings.syn.label);
  fprintf(f, "syn_comment=%d\n", g_settings.syn.comment);
  fprintf(f, "syn_directive=%d\n", g_settings.syn.directive);
  fprintf(f, "syn_string=%d\n", g_settings.syn.string);
  fprintf(f, "syn_normal=%d\n", g_settings.syn.text);
  fprintf(f, "syn_bracket1=%d\n", g_settings.syn.bracket1);
  fprintf(f, "syn_bracket2=%d\n", g_settings.syn.bracket2);
  fprintf(f, "syn_bracket3=%d\n", g_settings.syn.bracket3);
  fprintf(f, LAST_DIR_KEY "=%s\n", g_settings.last_dir);
  fprintf(f, "error_list=%d\n", g_settings.error_list);

  for (int i = 0; i < g_ndeclared; i++) {
    const SettingDef *d = g_declared[i].def;
    if (d->kind == SETTING_TEXT)
      fprintf(f, "%s=%s\n", d->key, g_settings.declared[i].text);
    else
      fprintf(f, "%s=%d\n", d->key, g_settings.declared[i].choice);
  }

  if (g_extra_len > 0)
    fwrite(g_extra_config, 1, g_extra_len, f);

  return 1;
}

void settings_save(void) {
  write_file_atomic(SETTINGS_FILE, settings_writer, NULL);
}

void settings_set_last_dir(const char *dir) {
  if (!dir || !dir[0])
    return;
  if (strcmp(g_settings.last_dir, dir) == 0)
    return; /* unchanged: avoid rewriting the config on every open */
  copy_str(g_settings.last_dir, dir, sizeof(g_settings.last_dir));
  settings_save();
}

void settings_remember_file_dir(const char *filepath) {
  if (!filepath || !filepath[0])
    return;

  /* Derive the parent directory of the file path. */
  char dir[512];
  copy_str(dir, filepath, sizeof(dir));
  char *slash = strrchr(dir, '/');
  if (slash && slash != dir)
    *slash = '\0';
  else
    strcpy(dir, "/"); /* file directly under the filesystem root */

  settings_set_last_dir(dir);
}

/* ================================================================
 * Finding a file for a setting
 * Recursively scans /documents for a file of a given name.
 * ================================================================ */
static int find_file_recursive(const char *dir, const char *want, char *out,
                               int outsz) {
  DIR *d = opendir(dir);
  if (!d)
    return 0;

  struct dirent *de;
  while ((de = readdir(d)) != NULL) {
    if (de->d_name[0] == '.')
      continue;

    char full[512];
    snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);

    struct stat st;
    if (stat(full, &st) != 0)
      continue;

    if (S_ISDIR(st.st_mode)) {
      if (find_file_recursive(full, want, out, outsz)) {
        closedir(d);
        return 1;
      }
    } else {
      /* the name matches whatever its case */
      if (strcasecmp(de->d_name, want) == 0) {
        strncpy(out, full, outsz - 1);
        out[outsz - 1] = '\0';
        closedir(d);
        return 1;
      }
    }
  }

  closedir(d);
  return 0;
}



/* ================================================================
 * Settings UI
 * ================================================================ */

typedef struct {
  NStudioSettings original;
  NStudioSettings current_frame;
  int idx_apply;
  int idx_restore;
} SettingsContext;

static void settings_ui_tick(GfxWindow *win) {
  SettingsContext *ctx = (SettingsContext *)win->user_data;

  if (g_settings.theme != ctx->current_frame.theme) {
    if (g_settings.theme == 0)
      settings_theme_dark(&g_settings);
    else if (g_settings.theme == 1)
      settings_theme_light(&g_settings);
  } else if (g_settings.theme != 2) {
    NStudioSettings *c = &g_settings;
    NStudioSettings *p = &ctx->current_frame;
    if (c->ui_bg != p->ui_bg || c->ui_fg != p->ui_fg ||
        c->ui_border_light != p->ui_border_light ||
        c->ui_border_dark != p->ui_border_dark ||
        c->ui_title_bg != p->ui_title_bg || c->ui_title_fg != p->ui_title_fg ||
        c->ui_accent != p->ui_accent ||
        c->ui_accent_text != p->ui_accent_text ||
        c->ui_item_bg != p->ui_item_bg || c->syn.keyword != p->syn.keyword ||
        c->syn.builtin != p->syn.builtin || c->syn.number != p->syn.number ||
        c->syn.label != p->syn.label || c->syn.comment != p->syn.comment ||
        c->syn.directive != p->syn.directive ||
        c->syn.string != p->syn.string || c->syn.text != p->syn.text ||
        c->syn.bracket1 != p->syn.bracket1 ||
        c->syn.bracket2 != p->syn.bracket2 ||
        c->syn.bracket3 != p->syn.bracket3) {
      g_settings.theme = 2;
    }
  }

  settings_apply_theme();

  int changed =
      (memcmp(&g_settings, &ctx->original, sizeof(NStudioSettings)) != 0);
  win->children[ctx->idx_apply]->disabled = !changed;
  win->children[ctx->idx_restore]->disabled = !changed;

  ctx->current_frame = g_settings;
}

/* The widgets of the Preferences window, gathered as they are made. */
#define PREFS_MAX_WIDGETS 112

typedef struct {
  GfxWidget *w[PREFS_MAX_WIDGETS];
  int n;
  int failed; /* a widget could not be made, or there was no room */
  /* The "find" buttons, and the declared setting each one fills. */
  int find_widget[SETTINGS_DECLARED_MAX];
  int find_setting[SETTINGS_DECLARED_MAX];
  int nfind;
} Prefs;

static int prefs_add(Prefs *p, GfxWidget *w) {
  if (!w || p->n >= PREFS_MAX_WIDGETS) {
    p->failed = 1;
    free(w);
    return -1;
  }
  p->w[p->n] = w;
  return p->n++;
}

/* Layout of every row: a label in the first column, its value in the second. */
#define PREFS_ROW_H 24
#define PREFS_COL1 10
#define PREFS_COL2 140
#define PREFS_VAL_W 110
#define PREFS_WIN_W 280

static void prefs_heading(Prefs *p, int *yy, const char *title) {
  prefs_add(p, widget_create_heading(PREFS_COL1, *yy,
                                     PREFS_WIN_W - PREFS_COL1 * 2, PREFS_ROW_H,
                                     title));
  *yy += PREFS_ROW_H;
}

static void prefs_label(Prefs *p, int yy, const char *text) {
  prefs_add(p, widget_create_label(PREFS_COL1, yy, PREFS_COL2 - PREFS_COL1,
                                   PREFS_ROW_H, text));
}

static void prefs_toggle(Prefs *p, int *yy, const char *label, int *value) {
  prefs_label(p, *yy, label);
  prefs_add(p, widget_create_toggle(PREFS_COL2, *yy, PREFS_VAL_W, PREFS_ROW_H,
                                    value));
  *yy += PREFS_ROW_H;
}

static void prefs_colour(Prefs *p, int *yy, const char *label, int *value,
                         const char **names) {
  prefs_label(p, *yy, label);
  prefs_add(p, widget_create_dropdown(PREFS_COL2, *yy, PREFS_VAL_W,
                                      PREFS_ROW_H, value, names,
                                      g_palette_size));
  *yy += PREFS_ROW_H;
}

/* The rows of one declared setting, and its "find" button when it has one. */
static void prefs_declared(Prefs *p, int *yy, int i) {
  const SettingDef *d = g_declared[i].def;
  SettingValue *v = &g_settings.declared[i];

  prefs_label(p, *yy, d->label);
  if (d->kind == SETTING_TEXT)
    prefs_add(p, widget_create_text(PREFS_COL2, *yy, PREFS_VAL_W, PREFS_ROW_H,
                                    v->text, d->maxlen, d->prompt));
  else
    prefs_add(p, widget_create_dropdown(PREFS_COL2, *yy, PREFS_VAL_W,
                                        PREFS_ROW_H, &v->choice,
                                        (const char **)d->choices,
                                        d->nchoices));
  *yy += PREFS_ROW_H;

  if (d->kind == SETTING_TEXT && d->find) {
    int at = prefs_add(p, widget_create_button(PREFS_COL1, *yy,
                                               PREFS_WIN_W - PREFS_COL1 * 2,
                                               PREFS_ROW_H, d->find_label));
    if (at >= 0) {
      p->find_widget[p->nfind] = at;
      p->find_setting[p->nfind] = i;
      p->nfind++;
    }
    *yy += PREFS_ROW_H;
  }
}

/* Fill declared setting `i` with the path of the file it names, searching
   /documents for it, or letting the user pick it when it is not there. */
static void prefs_find(int i) {
  const SettingDef *d = g_declared[i].def;
  char *value = g_settings.declared[i].text;
  char found[SETTING_TEXT_MAX];

  if (find_file_recursive("/documents", d->find, found, sizeof(found))) {
    copy_str(value, found, d->maxlen + 1);
    const char *ok2[2] = {"Found:", found};
    gfx_window_alert(d->find_label, ok2, 2, "OK");
    return;
  }

  char line[96];
  snprintf(line, sizeof(line), "%s not found in /documents.", d->find);
  const char *body[] = {line, "Please select it manually."};
  gfx_window_alert(d->find_label, body, 2, "OK");

  /* Every file listed: the one wanted is not a source */
  char picked[512];
  if (browser_pick_file("/documents", NULL, picked, sizeof(picked)))
    copy_str(value, picked, d->maxlen + 1);
}

void settings_ui_open(void) {
  static const char *theme_opts[] = {"Dark", "Light", "Custom"};
  const char *color_opts[32];
  for (int i = 0; i < g_palette_size && i < 32; i++)
    color_opts[i] = g_palette[i].name;

  /* The window's state holds two whole copies of the settings: allocated
     while it is open, it costs nothing the rest of the time. */
  Prefs *p = calloc(1, sizeof(*p));
  SettingsContext *ctx = malloc(sizeof(*ctx));
  if (!p || !ctx) {
    free(p);
    free(ctx);
    static const char *body[] = {"Not enough memory for Preferences."};
    gfx_window_alert("Preferences", body, 1, "OK");
    return;
  }
  int yy = 10;

  prefs_heading(p, &yy, "Behaviour");
  prefs_label(p, yy, "Tab Width:");
  prefs_add(p, widget_create_number(PREFS_COL2, yy, PREFS_VAL_W, PREFS_ROW_H,
                                     &g_settings.tab_width, 1, 8));
  int first_value = p->n - 1; /* where the focus starts */
  yy += PREFS_ROW_H;
  prefs_toggle(p, &yy, "Auto Indent:", &g_settings.auto_indent);
  prefs_toggle(p, &yy, "Syntax Colors:", &g_settings.syntax_highlight);
  prefs_toggle(p, &yy, "List Errors:", &g_settings.error_list);

  /* Each language's own settings, under its name */
  for (int i = 0; i < g_ndeclared; i++) {
    if (i == 0 || g_declared[i].title != g_declared[i - 1].title) {
      yy += 10;
      prefs_heading(p, &yy, g_declared[i].title);
    }
    prefs_declared(p, &yy, i);
  }

  yy += 10;
  prefs_heading(p, &yy, "Appearance");
  prefs_label(p, yy, "Base Theme:");
  prefs_add(p, widget_create_dropdown(PREFS_COL2, yy, PREFS_VAL_W,
                                       PREFS_ROW_H, &g_settings.theme,
                                       theme_opts, 3));
  yy += PREFS_ROW_H;
  prefs_colour(p, &yy, "Background:", &g_settings.ui_bg, color_opts);
  prefs_colour(p, &yy, "Text:", &g_settings.ui_fg, color_opts);
  prefs_colour(p, &yy, "Accent:", &g_settings.ui_accent, color_opts);
  prefs_colour(p, &yy, "Accent Text:", &g_settings.ui_accent_text,
               color_opts);
  prefs_colour(p, &yy, "Title Bar:", &g_settings.ui_title_bg, color_opts);
  prefs_colour(p, &yy, "Title Text:", &g_settings.ui_title_fg, color_opts);
  prefs_colour(p, &yy, "Gutter/Shade:", &g_settings.ui_item_bg, color_opts);
  prefs_colour(p, &yy, "Border Light:", &g_settings.ui_border_light,
               color_opts);
  prefs_colour(p, &yy, "Border Dark:", &g_settings.ui_border_dark,
               color_opts);

  yy += 10;
  prefs_heading(p, &yy, "Syntax");
  prefs_colour(p, &yy, "Normal Text:", &g_settings.syn.text, color_opts);
  prefs_colour(p, &yy, "Keywords:", &g_settings.syn.keyword, color_opts);
  prefs_colour(p, &yy, "Built-ins:", &g_settings.syn.builtin, color_opts);
  prefs_colour(p, &yy, "Numbers:", &g_settings.syn.number, color_opts);
  prefs_colour(p, &yy, "Labels:", &g_settings.syn.label, color_opts);
  prefs_colour(p, &yy, "Comments:", &g_settings.syn.comment, color_opts);
  prefs_colour(p, &yy, "Directives:", &g_settings.syn.directive, color_opts);
  prefs_colour(p, &yy, "Strings:", &g_settings.syn.string, color_opts);
  prefs_colour(p, &yy, "Brackets 1:", &g_settings.syn.bracket1, color_opts);
  prefs_colour(p, &yy, "Brackets 2:", &g_settings.syn.bracket2, color_opts);
  prefs_colour(p, &yy, "Brackets 3:", &g_settings.syn.bracket3, color_opts);
  yy += 14;

  int idx_apply = prefs_add(p, widget_create_button(10, yy, 125, PREFS_ROW_H,
                                                     "Apply"));
  int idx_restore = prefs_add(
      p, widget_create_button(145, yy, 125, PREFS_ROW_H, "Restore"));

  /* If any widget could not be made, free what we have and bail out rather
     than letting the window manager dereference a missing child. */
  if (p->failed) {
    for (int i = 0; i < p->n; i++)
      free(p->w[i]);
    free(p);
    free(ctx);
    return;
  }

  ctx->original = g_settings;
  ctx->current_frame = g_settings;
  ctx->idx_apply = idx_apply;
  ctx->idx_restore = idx_restore;

  GfxWindow win;
  win.x = (GFX_W - PREFS_WIN_W) / 2;
  win.y = (GFX_H - 220) / 2;
  win.w = PREFS_WIN_W;
  win.h = 220;
  win.title = "Preferences";
  win.theme = NULL;
  win.children = p->w;
  win.num_children = p->n;
  win.focused_idx = first_value;
  win.scroll_y = 0;
  win.user_data = ctx;
  win.on_tick = settings_ui_tick;

  for (;;) {
    int result = gfx_window_exec(&win);

    int find = -1;
    for (int f = 0; f < p->nfind; f++)
      if (result == p->find_widget[f])
        find = p->find_setting[f];

    if (find >= 0) {
      prefs_find(find);
    } else if (result == idx_apply) {
      ctx->original = g_settings;
      settings_save();
      win.focused_idx = first_value;
    } else if (result == idx_restore) {
      g_settings = ctx->original;
      ctx->current_frame = g_settings;
      settings_apply_theme();
      win.focused_idx = first_value;
    } else {
      int changed =
          (memcmp(&g_settings, &ctx->original, sizeof(NStudioSettings)) != 0);
      if (changed) {
        static const char *body[] = {"You have unapplied changes.",
                                     "What would you like to do?"};
        int choice = gfx_window_confirm3("Unsaved Changes", body, 2, "Apply",
                                         "Discard", "Cancel");
        if (choice == 0) {
          ctx->original = g_settings;
          settings_save();
          break;
        } else if (choice == 1) {
          g_settings = ctx->original;
          settings_apply_theme();
          break;
        }
      } else {
        break;
      }
    }
  }

  for (int i = 0; i < p->n; i++)
    free(p->w[i]);
  free(p);
  free(ctx);
}
