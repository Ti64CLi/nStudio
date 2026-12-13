/*
 * asmlang.c
 * ARM assembly as nasm reads it.  See asmlang.h.
 *
 * All keyword classification is driven by the vendored optab.c tables,
 * which are shared verbatim with the nasm assembler: whatever nasm
 * assembles is what the editor recognises.
 */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "asmlang.h"
#include "nasmlink.h"
#include "optab.h"

/* Copy a word slice into a NUL-terminated buffer for the optab
   classifiers.  Returns 0 if the word cannot be a keyword (too long). */
static int slice(const char *w, int wlen, char *buf, int bufsz) {
  if (wlen <= 0 || wlen >= bufsz)
    return 0;
  memcpy(buf, w, wlen);
  buf[wlen] = '\0';
  return 1;
}

int syn_is_reg(const char *word, int wlen) {
  char b[16];
  if (!slice(word, wlen, b, sizeof(b)))
    return 0;
  return is_reg(b) || is_psr(b) || is_coprocreg(b) || is_coproc(b);
}

int syn_is_shift(const char *word, int wlen) {
  char b[8];
  if (!slice(word, wlen, b, sizeof(b)))
    return 0;
  return is_shiftname(b) || strcasecmp(b, "RRX") == 0;
}

int syn_is_directive(const char *word, int wlen) {
  char b[16];
  if (!slice(word, wlen, b, sizeof(b)))
    return 0;
  return is_directive(b) || is_preasm_directive(b);
}

/* Full mnemonic match: the exact opname set nasm assembles, with a
   condition code accepted at any valid position (covers both the
   pre-UAL and UAL suffix orders). */
int syn_is_mnem(const char *word, int wlen) {
  char b[16], cand[16];
  if (!slice(word, wlen, b, sizeof(b)))
    return 0;
  if (is_opname(b))
    return 1;

  for (int p = 1; p + 2 <= wlen; p++) {
    char cc[3] = {b[p], b[p + 1], '\0'};
    if (!is_condcode(cc))
      continue;
    memcpy(cand, b, p);
    memcpy(cand + p, b + p + 2, wlen - p - 2);
    cand[wlen - 2] = '\0';
    if (is_conditionable(cand))
      return 1;
  }
  return 0;
}

/* Is this word a branch instruction (B/BL/BX + optional condition)?
   Used by ctrl+Enter jump-to-label.  BLX is intentionally absent:
   nasm does not assemble it. */
int is_branch_base(const char *w, int wlen) {
  char b[16], cand[16];
  if (!slice(w, wlen, b, sizeof(b)))
    return 0;
  if (is_branchop(b))
    return 1;

  for (int p = 1; p + 2 <= wlen; p++) {
    char cc[3] = {b[p], b[p + 1], '\0'};
    if (!is_condcode(cc))
      continue;
    memcpy(cand, b, p);
    memcpy(cand + p, b + p + 2, wlen - p - 2);
    cand[wlen - 2] = '\0';
    if (is_branchop(cand))
      return 1;
  }
  return 0;
}

/* A valid label word: letter first, then alnum/underscore (mirrors
   optab's is_valid_label, which needs NUL-terminated input). */
int syn_is_label_word(const char *word, int wlen) {
  if (wlen <= 0 || !isalpha((unsigned char)word[0]))
    return 0;
  for (int i = 1; i < wlen; i++) {
    if (!isalnum((unsigned char)word[i]) && word[i] != '_')
      return 0;
  }
  return 1;
}

int asmlang_label_def(const char *line, char *out, int outsz) {
  if (!isalpha((unsigned char)line[0]))
    return 0;
  int wlen = 0;
  while (isalnum((unsigned char)line[wlen]) || line[wlen] == '_')
    wlen++;
  if (wlen >= outsz)
    return 0;
  if (syn_is_reg(line, wlen) || syn_is_mnem(line, wlen) ||
      syn_is_shift(line, wlen) || syn_is_directive(line, wlen))
    return 0;
  memcpy(out, line, (size_t)wlen);
  out[wlen] = '\0';
  return wlen;
}

int asmlang_mentions(const char *line, const char *name) {
  int nlen = (int)strlen(name);
  for (int i = 0; line[i] && line[i] != ';';) {
    if (!isalnum((unsigned char)line[i]) && line[i] != '_') {
      i++;
      continue;
    }
    int ws = i;
    while (isalnum((unsigned char)line[i]) || line[i] == '_')
      i++;
    if (i - ws == nlen && strncmp(line + ws, name, (size_t)nlen) == 0)
      return 1;
  }
  return 0;
}

void asmlang_classify(const char *line, int len, unsigned char *roles) {
  int i = 0;

  while (i < len) {
    char c = line[i];

    if (c == ';') {
      while (i < len)
        roles[i++] = LANG_COMMENT;
      break;
    }

    if (c == '"' || c == '\'') {
      char delim = c;
      roles[i++] = LANG_STRING;
      while (i < len && line[i] != delim)
        roles[i++] = LANG_STRING;
      if (i < len)
        roles[i++] = LANG_STRING;
      continue;
    }

    /* Immediates: #... (named constants too) and any digit-led literal
       (decimal, 0x hex, 0 octal, 0b binary). */
    if (c == '#' || isdigit((unsigned char)c)) {
      while (i < len && !isspace((unsigned char)line[i]) && line[i] != ',' &&
             line[i] != ']' && line[i] != ')' && line[i] != ';')
        roles[i++] = LANG_NUMBER;
      continue;
    }

    if (isalpha((unsigned char)c) || c == '_') {
      int start = i;
      while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '_'))
        i++;
      int wlen = i - start;

      unsigned char role = LANG_TEXT;
      if (syn_is_reg(line + start, wlen))
        role = LANG_REGISTER;
      else if (syn_is_mnem(line + start, wlen) ||
               syn_is_shift(line + start, wlen))
        role = LANG_KEYWORD;
      else if (syn_is_directive(line + start, wlen))
        role = LANG_DIRECTIVE;
      else if (start == 0 && syn_is_label_word(line + start, wlen))
        role = LANG_LABEL;

      memset(roles + start, role, (size_t)wlen);
      continue;
    }

    roles[i++] = LANG_TEXT;
  }
}

/* Handles a leading label token: every word of the line is tried, up to its
   comment. */
int asmlang_swi_number(const char *line, int len, long *out_num) {
  int i = 0;
  while (i < len) {
    while (i < len && (line[i] == ' ' || line[i] == '\t'))
      i++;
    if (i >= len || line[i] == ';')
      break;

    int start = i;
    while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '_'))
      i++;
    int tok_len = i - start;

    if (tok_len == 3 && (strncasecmp(line + start, "swi", 3) == 0 ||
                         strncasecmp(line + start, "svc", 3) == 0)) {
      while (i < len && (line[i] == ' ' || line[i] == '\t'))
        i++;
      if (i < len && line[i] == '#')
        i++;
      if (i < len) {
        char *end;
        long v = strtol(line + i, &end, 0);
        if (end != line + i) {
          *out_num = v;
          return 1;
        }
      }
      return 0;
    }
    while (i < len && line[i] != ' ' && line[i] != '\t' && line[i] != ';')
      i++;
  }
  return 0;
}

int asmlang_branch_target(const char *line, char *out, int outsz, int *why) {
  int len = (int)strlen(line);

  int i = 0;
  while (i < len && (line[i] == ' ' || line[i] == '\t'))
    i++;
  int mstart = i;
  while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '_'))
    i++;
  int mlen = i - mstart;

  if (mlen == 0 || !is_branch_base(line + mstart, mlen))
    return LANG_JUMP_NONE;

  while (i < len && (line[i] == ' ' || line[i] == '\t'))
    i++;
  int ostart = i;
  while (i < len && line[i] != ' ' && line[i] != '\t' && line[i] != ',' &&
         line[i] != ';')
    i++;
  int olen = i - ostart;

  if (olen == 0) {
    *why = 0;
    return LANG_JUMP_WHY;
  }
  if (olen >= outsz)
    olen = outsz - 1;
  memcpy(out, line + ostart, (size_t)olen);
  out[olen] = '\0';

  if (syn_is_reg(out, olen)) {
    *why = 1;
    return LANG_JUMP_WHY;
  }
  return LANG_JUMP_NAME;
}

const ProjectLang asmlang_project = {nasmlink_include_operand,
                                     nasmlink_resolve_include,
                                     asmlang_label_def, asmlang_mentions};
