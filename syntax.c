/*
 * syntax.c
 * Coloured line rendering for the nStudio editor.
 *
 * Knows no language: the one the line is written in says what each character
 * is (lang.h), and this draws it in the theme's colour for that role.  The
 * brackets of ordinary text are coloured here, by nesting depth, which is the
 * same in every language.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "settings.h"
#include "syntax.h"

#define C_FG settings_col(g_settings.ui_fg)
#define C_CMT settings_col(g_settings.syn.comment)

static uint16_t role_colour(unsigned char role) {
  switch (role) {
  case LANG_KEYWORD:
    return settings_col(g_settings.syn.mnem);
  case LANG_REGISTER:
    return settings_col(g_settings.syn.reg);
  case LANG_NUMBER:
    return settings_col(g_settings.syn.imm);
  case LANG_LABEL:
    return settings_col(g_settings.syn.label);
  case LANG_COMMENT:
    return C_CMT;
  case LANG_DIRECTIVE:
    return settings_col(g_settings.syn.directive);
  case LANG_STRING:
    return settings_col(g_settings.syn.string);
  default:
    return C_FG;
  }
}

/* Number of colours the bracket-nesting cycle rotates through. */
#define BRACKET_DEPTH_COLORS 3

/*
 * Colour for a bracket at nesting depth `depth`, so a matching pair (which is
 * looked up at the same depth) shares a colour and nested pairs differ.  The
 * cycle repeats beyond the third level, which is deep enough that the pairing
 * stays readable in practice.
 *
 * The three colours are configurable in Settings.  Their defaults are the
 * register, immediate and directive colours of each theme, which is what the
 * depths borrowed before they had settings of their own - so an existing
 * configuration keeps the appearance it had.
 */
static uint16_t bracket_depth_color(int depth) {
  switch (depth % BRACKET_DEPTH_COLORS) {
  case 0:
    return settings_col(g_settings.syn.bracket1);
  case 1:
    return settings_col(g_settings.syn.bracket2);
  default:
    return settings_col(g_settings.syn.bracket3);
  }
}

/* The roles of the line being drawn.  Ordinary lines use the fixed buffer; a
   longer one grows a second, kept from line to line.  NULL from roles_for()
   means there is no memory for this line's, and it is drawn uncoloured. */
#define ROLES_STATIC 1024

static unsigned char roles_static[ROLES_STATIC];
static unsigned char *roles_dyn = NULL;
static int roles_dyn_cap = 0;

static unsigned char *roles_for(int n) {
  if (n <= ROLES_STATIC)
    return roles_static;
  if (n > roles_dyn_cap) {
    unsigned char *grown = realloc(roles_dyn, (size_t)n);
    if (!grown)
      return NULL;
    roles_dyn = grown;
    roles_dyn_cap = n;
  }
  return roles_dyn;
}

static int is_word_char(char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z') || c == '_';
}

void render_line_highlighted(const Language *lang, const char *line_buf,
                             int px, int py, uint16_t bg, int col_off,
                             int max_w) {
  int len = (int)strlen(line_buf);
  int i = 0;
  int draw_x = px - col_off * GFX_CHAR_W;
  int bracket_depth = 0; /* nesting depth for bracket-pair colourisation */

  /* What each character is, as far as the line can show: what a character is
     depends on those before it, never on those after its own word.  With
     colouring off, or in plain text, there is nothing to ask. */
  const unsigned char *roles = NULL;
  if (lang->classify && g_settings.syntax_highlight) {
    int n = col_off + max_w / GFX_CHAR_W + 1;
    if (n > len)
      n = len;
    while (n < len && is_word_char(line_buf[n]))
      n++; /* never half a word: it would be read as another */

    unsigned char *buf = roles_for(n);
    if (buf) {
      lang->classify(line_buf, n, buf);
      roles = buf;
    }
  }

#define DRAWC(ch, fg)                                                          \
  do {                                                                         \
    if (draw_x >= px && draw_x + GFX_CHAR_W <= px + max_w)                     \
      gfx_drawchar(draw_x, py, (ch), (fg), bg);                                \
    else if (draw_x >= px + max_w)                                             \
      goto done_line;                                                          \
    draw_x += GFX_CHAR_W;                                                      \
  } while (0)

  while (i < len) {
    char c = line_buf[i];

    if (!roles) {
      DRAWC(c, C_FG);
      i++;
      continue;
    }

    if (roles[i] != LANG_TEXT) {
      DRAWC(c, role_colour(roles[i]));
      i++;
      continue;
    }

    /* Bracket-pair colourisation: colour each bracket by nesting depth so a
       matching pair shares a colour.  Brackets inside strings and comments
       have those roles, so only code brackets are coloured. */
    if (c == '(' || c == '[' || c == '{') {
      DRAWC(c, bracket_depth_color(bracket_depth));
      bracket_depth++;
      i++;
      continue;
    }
    if (c == ')' || c == ']' || c == '}') {
      if (bracket_depth > 0)
        bracket_depth--;
      DRAWC(c, bracket_depth_color(bracket_depth));
      i++;
      continue;
    }

    DRAWC(c, C_FG);
    i++;
  }

done_line:
  /* The language's note on the line, after it */
  if (lang->hint) {
    char hint[64] = "  ";
    if (lang->hint(line_buf, len, hint + 2, (int)sizeof(hint) - 2) > 0) {
      int h_i = 0;
      while (hint[h_i]) {
        if (draw_x >= px && draw_x + GFX_CHAR_W <= px + max_w) {
          gfx_drawchar(draw_x, py, hint[h_i], C_CMT, bg);
        } else if (draw_x >= px + max_w) {
          break;
        }
        draw_x += GFX_CHAR_W;
        h_i++;
      }
    }
  }

  /* Clear remaining visual line */
  if (draw_x < px + max_w) {
    int fill_x = draw_x < px ? px : draw_x;
    if (fill_x < px + max_w)
      gfx_fillrect(fill_x, py, px + max_w - fill_x, GFX_FONT_H, bg);
  }
#undef DRAWC
}
