/*
 * asmlang.h
 * ARM assembly as nasm reads it: which words are keywords, the label a line
 * defines, the names it mentions - and, for the project index, the language
 * description that brings these together with nasm's INCLUDE rules.
 *
 * One reading shared by the highlighter, the editor's label commands and the
 * project index, so they cannot disagree.  Needs only optab and nasmlink,
 * which makes it buildable on the host for the unit tests.
 */
#ifndef ASMLANG_H_INCLUDED
#define ASMLANG_H_INCLUDED

#include "lang.h" /* LangRole and the LANG_JUMP_* answers */
#include "project.h"

/* Word-slice classifiers (word need not be NUL-terminated); all are
   backed by the vendored optab.c tables shared with nasm. */
int syn_is_mnem(const char *word, int wlen);
int syn_is_reg(const char *word, int wlen);
int syn_is_shift(const char *word, int wlen);
int syn_is_directive(const char *word, int wlen);
int syn_is_label_word(const char *word, int wlen);
int is_branch_base(const char *w, int wlen);

/*
 * The label `line` defines, under nasm's rule: a word in column 0, letter
 * first then letters, digits or '_', that is not a register, mnemonic, shift
 * or directive.  Copies it into `out` and returns its length; returns 0 when
 * the line defines none, or the name does not fit in `outsz`.
 */
int asmlang_label_def(const char *line, char *out, int outsz);

/*
 * Whether `line` mentions `name` as a whole word before its comment (the
 * first ';').  Case-sensitive, like nasm's labels: "LOOP" is not "loop", and
 * neither is "loopback".
 */
int asmlang_mentions(const char *line, const char *name);

/*
 * The role of each character of `line`, for colouring: roles[0..len) receive
 * LangRole values.  A ';' outside quotes starts a comment; "..." and '...' are
 * strings; '#' or a digit starts a number, up to the next blank, ',', ']', ')'
 * or ';'; a word is a register, an instruction (or shift name), a directive,
 * or - in column 0 and shaped like one - the label the line defines.
 */
void asmlang_classify(const char *line, int len, unsigned char *roles);

/* If `line` holds a SWI or SVC with a number for operand ('#' optional,
   decimal or 0x hex), store the number and return 1; otherwise 0. */
int asmlang_swi_number(const char *line, int len, long *out_num);

/*
 * What a branch line jumps to.  When the first word of `line` is B, BL or BX
 * (with or without a condition), its operand is the target: returns
 * LANG_JUMP_NAME with the operand copied into `out` (cut to fit), or
 * LANG_JUMP_WHY when there is none or it is a register - `*why` then tells
 * which: 0 for no operand, 1 for a register.  Any other line is
 * LANG_JUMP_NONE.
 */
int asmlang_branch_target(const char *line, char *out, int outsz, int *why);

/* ARM assembly for the project index (project.h): INCLUDE and GET as
   nasmlink reads and resolves them, and labels as above. */
extern const ProjectLang asmlang_project;

#endif /* ASMLANG_H_INCLUDED */
