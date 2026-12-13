/*
 * syntax.h
 * Coloured line rendering, for whatever language the line is written in.
 */
#ifndef SYNTAX_H_INCLUDED
#define SYNTAX_H_INCLUDED

#include <stdint.h>

#include "lang.h"

/*
 * Draw `line_buf` at (px, py), scrolled `col_off` columns to the left and
 * clipped to `max_w` pixels, on background `bg`; the rest of the width is
 * cleared.  Each character takes the colour of its role in `lang`, brackets
 * that of their nesting depth, and the language's hint for the line follows
 * it.  Plain text, and any language while Syntax Colors is off in Preferences,
 * are drawn in the text colour alone.
 */
void render_line_highlighted(const Language *lang, const char *line_buf,
                             int px, int py, uint16_t bg, int col_off,
                             int max_w);

#endif /* SYNTAX_H_INCLUDED */
