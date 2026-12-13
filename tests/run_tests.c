/*
 * tests/run_tests.c
 * Host-side regression tests for nStudio's pure modules.
 *
 * These are compiled and run on the development host with the system
 * compiler (see `make test`), NOT with the Ndless toolchain.  They cover
 * only the modules that have no editor / graphics / Ndless dependency:
 *   util, optab, gapbuf, asmdiag, asmdb
 * The UI, rendering and syntax renderer (which pulls in gfx.h -> <keys.h>)
 * are deliberately out of scope; syntax classification is exercised here
 * through optab, which is what it delegates to.
 *
 * POSIX host-only: uses mkstemp()/unlink() for the diagnostics fixture.
 * Every assertion is grounded in the current source, never a guess.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "asmdb.h"
#include "asmdiag.h"
#include "asmlang.h"
#include "fileio.h"
#include "gapbuf.h"
#include "nasmlink.h"
#include "optab.h"
#include "project.h"
#include "textdiff.h"
#include "undo.h"
#include "util.h"

/* ================================================================ */
/* Allocation fault injection                                       */
/*                                                                  */
/* The link wraps malloc/realloc (see the Makefile) so a test can    */
/* make the next allocation fail.  Arm it immediately before the     */
/* call under test and disarm immediately after: everything else,    */
/* printf included, allocates too.                                   */
/* ================================================================ */
extern void *__real_malloc(size_t n);
extern void *__real_realloc(void *p, size_t n);

static int g_alloc_countdown = -1; /* -1 = never fail */

void *__wrap_malloc(size_t n) {
  if (g_alloc_countdown >= 0 && g_alloc_countdown-- == 0)
    return NULL;
  return __real_malloc(n);
}

void *__wrap_realloc(void *p, size_t n) {
  if (g_alloc_countdown >= 0 && g_alloc_countdown-- == 0)
    return NULL;
  return __real_realloc(p, n);
}

/* Let `n` allocations succeed, then fail the next one. */
static void fail_alloc_after(int n) { g_alloc_countdown = n; }
static void fail_alloc_never(void) { g_alloc_countdown = -1; }

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    g_checks++;                                                                \
    if (!(cond)) {                                                             \
      g_fails++;                                                               \
      printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                 \
    }                                                                          \
  } while (0)

/* ================================================================ */
/* util                                                             */
/* ================================================================ */
static void test_util(void) {
  printf("util\n");

  /* strncaseeq: case-insensitive, stops at NUL in either operand */
  CHECK(strncaseeq("MOV", "mov", 3) == 1);
  CHECK(strncaseeq("mov", "mvn", 3) == 0);
  CHECK(strncaseeq("move", "moved", 3) == 1); /* first 3 match */
  CHECK(strncaseeq("abc", "abc", 5) == 1);    /* NUL reached before n */
  CHECK(strncaseeq("abc", "abd", 5) == 0);
  CHECK(strncaseeq("ab", "abc", 5) == 0); /* differing length at NUL */

  /* strupper */
  char up[16];
  strupper("mov", up, sizeof(up));
  CHECK(strcmp(up, "MOV") == 0);
  strupper("Ldr12", up, sizeof(up));
  CHECK(strcmp(up, "LDR12") == 0);

  /* my_isalnum: letters and digits only, not '_' or punctuation */
  CHECK(my_isalnum('a') == 1);
  CHECK(my_isalnum('Z') == 1);
  CHECK(my_isalnum('7') == 1);
  CHECK(my_isalnum('_') == 0);
  CHECK(my_isalnum(' ') == 0);
}

/* ================================================================ */
/* optab  (the shared classification source of truth)              */
/* ================================================================ */
/* The back-and-forth scroll of a text too wide for its space. */
static void test_scroll_bounce(void) {
  /* a text that fits never moves */
  CHECK(scroll_bounce(0, 5, 0) == 0);
  CHECK(scroll_bounce(0, 5, 1234) == 0);
  CHECK(scroll_bounce(-40, 5, 7) == 0);

  /* 10 pixels too wide, resting 3 ticks at each end: one cycle is 26 ticks */
  static const int want[26] = {0, 0, 0,                       /* rest */
                               0, 1, 2, 3, 4, 5, 6, 7, 8, 9, /* out  */
                               10, 10, 10,                    /* rest */
                               10, 9, 8, 7, 6, 5, 4, 3, 2, 1 /* back */};
  for (unsigned t = 0; t < 26 * 3; t++)
    CHECK(scroll_bounce(10, 3, t) == want[t % 26]);

  /* it never jumps: a pixel at most between two ticks, within its range,
     reaching both ends - whatever the sizes, and across the wrap of the
     tick counter's cycle */
  static const int overs[] = {1, 2, 7, 320, 2755};
  static const int pauses[] = {0, 1, 60};
  for (unsigned o = 0; o < sizeof(overs) / sizeof(overs[0]); o++)
    for (unsigned p = 0; p < sizeof(pauses) / sizeof(pauses[0]); p++) {
      int over = overs[o], pause = pauses[p];
      unsigned period = 2u * (unsigned)(over + pause);
      int prev = scroll_bounce(over, pause, 0), lo = prev, hi = prev, ok = 1;
      for (unsigned t = 1; t <= 2 * period; t++) {
        int at = scroll_bounce(over, pause, t);
        if (at < 0 || at > over || at - prev > 1 || prev - at > 1)
          ok = 0;
        if (at < lo)
          lo = at;
        if (at > hi)
          hi = at;
        prev = at;
      }
      CHECK(ok);
      CHECK(lo == 0 && hi == over);
      CHECK(scroll_bounce(over, pause, 0) == 0);
    }

  /* a negative pause is no pause */
  CHECK(scroll_bounce(4, -3, 4) == 4);
  CHECK(scroll_bounce(4, -3, 5) == 3);
}

static void test_optab(void) {
  printf("optab\n");

  /* registers, including the sp/lr/pc aliases */
  CHECK(get_reg_num("r0") == 0);
  CHECK(get_reg_num("R15") == 15);
  CHECK(get_reg_num("sp") == 13);
  CHECK(get_reg_num("lr") == 14);
  CHECK(get_reg_num("pc") == 15);
  CHECK(get_reg_num("r16") == -1);
  CHECK(is_reg("r7") == 1);
  CHECK(is_reg("mov") == 0);

  /* condition codes */
  CHECK(get_condcode_value("eq") == 0);
  CHECK(get_condcode_value("AL") == 14);
  CHECK(is_condcode("ne") == 1);
  CHECK(is_condcode("xy") == 0);

  /* opnames: mnemonics + directives, case-insensitive */
  CHECK(is_opname("mov") == 1);
  CHECK(is_opname("MOV") == 1);
  CHECK(is_opname("ldr") == 1);
  CHECK(is_opname("b") == 1);
  CHECK(is_opname("bl") == 1);
  CHECK(is_opname("bx") == 1);
  CHECK(is_opname("align") == 1);   /* directive is an opname */
  CHECK(is_opname("include") == 1); /* pre-assembly directive */
  CHECK(is_opname("bogusop") == 0);
  CHECK(is_opname("frobnicate") == 0);

  /* conditionable excludes directives, includes real instructions */
  CHECK(is_conditionable("mov") == 1);
  CHECK(is_conditionable("b") == 1);
  CHECK(is_conditionable("align") == 0);
  CHECK(is_conditionable("include") == 0);

  /* directives */
  CHECK(is_directive("EQU") == 1);
  CHECK(is_directive("align") == 1);
  CHECK(is_directive("mov") == 0);
  CHECK(is_preasm_directive("include") == 1);
  CHECK(is_preasm_directive("get") == 1);
  CHECK(is_preasm_directive("align") == 0);

  /* branch ops (BLX intentionally absent - nasm does not assemble it) */
  CHECK(is_branchop("b") == 1);
  CHECK(is_branchop("bl") == 1);
  CHECK(is_branchop("bx") == 1);
  CHECK(is_branchop("blx") == 0);

  /* shift names (RRX is handled separately by syntax.c, not here) */
  CHECK(is_shiftname("lsl") == 1);
  CHECK(is_shiftname("ROR") == 1);
  CHECK(is_shiftname("rrx") == 0);

  /* other operand keywords */
  CHECK(is_psr("cpsr") == 1);
  CHECK(is_coprocreg("c0") == 1);
  CHECK(is_coproc("p15") == 1);

  /* labels: letter first, then alnum/underscore */
  CHECK(is_valid_label("start") == 1);
  CHECK(is_valid_label("lab_1") == 1);
  CHECK(is_valid_label("_x") == 0); /* must start with a letter */
  CHECK(is_valid_label("1x") == 0);
  CHECK(is_valid_label("") == 0);
}

/* ================================================================ */
/* gapbuf                                                           */
/* ================================================================ */
static void test_gapbuf(void) {
  printf("gapbuf\n");

  GapBuf g;
  gb_init(&g);

  /* empty buffer is one (empty) line */
  rebuild_lines(&g);
  CHECK(gb_len(&g) == 0);
  CHECK(num_lines == 1);
  CHECK(line_starts[0] == 0);
  CHECK(line_len(&g, 0) == 0);
  CHECK(g_lines_truncated == 0);

  /* three lines of two chars each */
  gb_inserts(&g, "ab\ncd\nef");
  CHECK(gb_len(&g) == 8);
  rebuild_lines(&g);
  CHECK(num_lines == 3);
  CHECK(line_starts[0] == 0);
  CHECK(line_starts[1] == 3);
  CHECK(line_starts[2] == 6);
  CHECK(line_len(&g, 0) == 2);
  CHECK(line_len(&g, 1) == 2);
  CHECK(line_len(&g, 2) == 2); /* last line runs to end of buffer */

  /* gb_get reads logical indices across the gap */
  CHECK(gb_get(&g, 0) == 'a');
  CHECK(gb_get(&g, 2) == '\n');
  CHECK(gb_get(&g, 7) == 'f');

  /* insert in the middle: "ab\nXcd\nef" */
  gb_move(&g, 3);
  CHECK(gb_insert(&g, 'X') == 1);
  CHECK(gb_len(&g) == 9);
  CHECK(gb_get(&g, 3) == 'X');
  CHECK(gb_get(&g, 4) == 'c');
  rebuild_lines(&g);
  CHECK(num_lines == 3);
  CHECK(line_len(&g, 1) == 3); /* "Xcd" */

  /* backspace/delete around the cursor (currently at 4) */
  gb_backspace(&g); /* removes 'X' at logical 3 */
  CHECK(gb_len(&g) == 8);
  CHECK(gb_get(&g, 3) == 'c');

  gb_free(&g);

  /* gb_insert_n is NUL-safe (binary round trip) */
  GapBuf b;
  gb_init(&b);
  char raw[4] = {'x', 'y', '\0', 'z'};
  CHECK(gb_insert_n(&b, raw, 4) == 4);
  CHECK(gb_len(&b) == 4);
  CHECK(gb_get(&b, 2) == '\0');
  CHECK(gb_get(&b, 3) == 'z');
  gb_free(&b);
}

/* Differential test for lines_shift(): drive a buffer through many random
   single-character edits, maintaining the line table the way editor.c does -
   lines_shift() when no line break is involved, rebuild_lines() otherwise -
   and after every edit assert the table is byte-for-byte what a full rescan
   would have produced.  This is what guarantees the cheap path cannot drift
   from the authoritative one. */
static void test_lines_shift(void) {
  printf("lines_shift\n");

  GapBuf g;
  gb_init(&g);
  gb_inserts(&g, "start\n mov r0, #1\n add r1, r2\nloop\n bx lr\n");
  rebuild_lines(&g);

  unsigned seed = 12345;
  int mismatches = 0;
  static int saved_starts[8192];
  int saved_n;

  for (int step = 0; step < 4000; step++) {
    seed = seed * 1103515245u + 12345u;
    int len = gb_len(&g);
    int pos = len ? (int)((seed >> 8) % (unsigned)(len + 1)) : 0;
    int insert = ((seed >> 3) & 1) || len < 8;

    if (insert) {
      /* mostly ordinary characters, occasionally a newline */
      char c = (((seed >> 16) % 11u) == 0) ? '\n' : (char)('a' + (seed >> 20) % 26u);
      int before = gb_len(&g);
      gb_move(&g, pos);
      gb_insert(&g, c);
      if (c == '\n')
        rebuild_lines(&g);
      else
        lines_shift(pos, gb_len(&g) - before);
    } else {
      if (pos == len)
        pos--; /* delete a character that exists (len >= 8 here) */
      char c = gb_get(&g, pos);
      gb_move(&g, pos);
      gb_delete(&g);
      if (c == '\n')
        rebuild_lines(&g);
      else
        lines_shift(pos, -1);
    }

    /* compare the maintained table against a fresh full rescan */
    saved_n = num_lines;
    memcpy(saved_starts, line_starts, sizeof(int) * (size_t)num_lines);
    rebuild_lines(&g);
    if (saved_n != num_lines ||
        memcmp(saved_starts, line_starts, sizeof(int) * (size_t)num_lines) != 0)
      mismatches++;
  }
  CHECK(mismatches == 0);
  gb_free(&g);

  /* A line start exactly at the edit position must not move: inserting at the
     head of a line leaves that line starting where it was. */
  GapBuf h;
  gb_init(&h);
  gb_inserts(&h, "ab\ncd\n");
  rebuild_lines(&h);
  int second = line_starts[1]; /* start of "cd" */
  gb_move(&h, second);
  gb_insert(&h, 'X'); /* insert at the head of line 1 */
  lines_shift(second, 1);
  CHECK(line_starts[1] == second);
  CHECK(num_lines == 3);
  rebuild_lines(&h);
  CHECK(line_starts[1] == second); /* and the rescan agrees */
  gb_free(&h);

  /* The table grows past the old fixed 4096-line cap. */
  GapBuf big;
  gb_init(&big);
  const int BIG_LINES = 20000;
  for (int i = 0; i < BIG_LINES; i++)
    gb_inserts(&big, "x\n");
  rebuild_lines(&big);
  CHECK(num_lines == BIG_LINES + 1); /* trailing newline opens a last line */
  CHECK(g_lines_truncated == 0);
  CHECK(line_starts[BIG_LINES] == BIG_LINES * 2);
  CHECK(line_len(&big, 0) == 1);
  gb_free(&big);
  lines_free();
  CHECK(num_lines == 0);
}

/* ================================================================ */
/* textdiff  (minimal changed span, the basis of delta undo)        */
/* ================================================================ */

/* Assert one diff, and verify the span really does turn `a` into `b`. */
static void check_diff(const char *a, int alen, const char *b, int blen,
                       int want_pos, int want_alen, int want_blen) {
  int pos, da, db;
  buf_diff_span(a, alen, b, blen, &pos, &da, &db);
  CHECK(pos == want_pos);
  CHECK(da == want_alen);
  CHECK(db == want_blen);

  /* Reconstruct b from a by replacing a[pos, pos+da) with b[pos, pos+db). */
  char out[256];
  int n = 0;
  memcpy(out, a, (size_t)pos);
  n = pos;
  memcpy(out + n, b + pos, (size_t)db);
  n += db;
  memcpy(out + n, a + pos + da, (size_t)(alen - pos - da));
  n += alen - pos - da;
  CHECK(n == blen);
  CHECK(memcmp(out, b, (size_t)blen) == 0);
}

static void test_textdiff(void) {
  printf("textdiff\n");

  /* identical: nothing differs */
  check_diff("abc", 3, "abc", 3, 3, 0, 0);
  check_diff("", 0, "", 0, 0, 0, 0);

  /* single-character insert at head, middle, tail */
  check_diff("bc", 2, "abc", 3, 0, 0, 1);
  check_diff("ac", 2, "abc", 3, 1, 0, 1);
  check_diff("ab", 2, "abc", 3, 2, 0, 1);

  /* single-character delete at head, middle, tail */
  check_diff("abc", 3, "bc", 2, 0, 1, 0);
  check_diff("abc", 3, "ac", 2, 1, 1, 0);
  check_diff("abc", 3, "ab", 2, 2, 1, 0);

  /* replacement, and a longer run */
  check_diff("abc", 3, "axc", 3, 1, 1, 1);
  check_diff("a-----b", 7, "a+b", 3, 1, 5, 1);

  /* from/to empty */
  check_diff("", 0, "abc", 3, 0, 0, 3);
  check_diff("abc", 3, "", 0, 0, 3, 0);

  /* repeated characters: the prefix eats everything, so the suffix scan must
     not overlap it (the classic off-by-one in this algorithm) */
  check_diff("aa", 2, "aaa", 3, 2, 0, 1);
  check_diff("aaa", 3, "aa", 2, 2, 1, 0);
  check_diff("aaaa", 4, "aa", 2, 2, 2, 0);

  /* NUL bytes are ordinary data */
  check_diff("a\0c", 3, "a\0xc", 4, 2, 0, 1);

  /* realistic editing: typing into a line of assembly */
  check_diff(" mov r0, #1\n", 12, " mov r0, #12\n", 13, 11, 0, 1);
  check_diff("start\n bx lr\n", 13, "start\n\n bx lr\n", 14, 6, 0, 1);

  /*
   * Exhaustive check over a small alphabet: for every pair of strings up to
   * length 4 over {a,b}, the reported span must reconstruct b from a exactly.
   * This is what makes the primitive trustworthy enough to drive undo.
   */
  char sa[8], sb[8];
  int checked = 0, bad = 0;
  for (int la = 0; la <= 4; la++) {
    for (int ia = 0; ia < (1 << la); ia++) {
      for (int k = 0; k < la; k++)
        sa[k] = (char)('a' + ((ia >> k) & 1));
      for (int lb = 0; lb <= 4; lb++) {
        for (int ib = 0; ib < (1 << lb); ib++) {
          for (int k = 0; k < lb; k++)
            sb[k] = (char)('a' + ((ib >> k) & 1));

          int pos, da, db;
          buf_diff_span(sa, la, sb, lb, &pos, &da, &db);

          /* well-formed: non-negative, inside both buffers */
          if (pos < 0 || da < 0 || db < 0 || pos + da > la || pos + db > lb) {
            bad++;
            continue;
          }
          /* and it reconstructs b */
          char out[16];
          int n = 0;
          memcpy(out, sa, (size_t)pos);
          n = pos;
          memcpy(out + n, sb + pos, (size_t)db);
          n += db;
          memcpy(out + n, sa + pos + da, (size_t)(la - pos - da));
          n += la - pos - da;
          if (n != lb || memcmp(out, sb, (size_t)lb) != 0)
            bad++;

          /* Minimal: when both regions are non-empty their first and last
             bytes must differ, or the common prefix/suffix scans stopped
             early and we are storing more than the edit actually changed. */
          if (da > 0 && db > 0) {
            if (sa[pos] == sb[pos] ||
                sa[pos + da - 1] == sb[pos + db - 1])
              bad++;
          }
          checked++;
        }
      }
    }
  }
  CHECK(checked == 961); /* (1+2+4+8+16)^2 pairs */
  CHECK(bad == 0);
}

/* ================================================================ */
/* undo  (delta history)                                            */
/* ================================================================ */

/* Apply a delta to `text` the way the editor applies it to the gap buffer:
   replace [pos, pos+rm) with `ins`.  Returns the new length. */
static int apply_span(char *text, int len, int pos, int rm, const char *ins,
                      int ins_len) {
  memmove(text + pos + ins_len, text + pos + rm, (size_t)(len - pos - rm));
  if (ins_len)
    memcpy(text + pos, ins, (size_t)ins_len);
  return len - rm + ins_len;
}

static void test_undo(void) {
  printf("undo\n");
  undo_reset();
  CHECK(undo_can_undo() == 0);
  CHECK(undo_can_redo() == 0);

  /* The three outcomes are distinct, which is what lets a caller tell "there
     was nothing to record" from "a real change could not be recorded".
     Conflating them is what allowed a stale entry to be applied to a buffer
     that had moved on. */
  CHECK(undo_record("abc", 3, "abc", 3, 0, 0, 0, 0, 0, 0) == 0); /* identical */
  CHECK(undo_can_undo() == 0);
  CHECK(undo_record("abc", 3, "abd", 3, 0, 0, 0, 0, 0, 0) == 1); /* stored */
  CHECK(undo_can_undo() == 1);
  undo_reset();
  /* The -1 outcome needs allocation failure, which this harness cannot yet
     inject; see the fault-injection note in the roadmap. */

  /* One edit: "abc" -> "axbc" */
  CHECK(undo_record("abc", 3, "axbc", 4, 1, -1, 0, 2, -1, 0) == 1);
  CHECK(undo_can_undo() == 1);
  CHECK(undo_can_redo() == 0);

  char text[256];
  int len;

  /* Undo restores the earlier text and the cursor from before the edit. */
  const UndoDelta *d = undo_take_undo();
  CHECK(d != NULL);
  if (d) {
    CHECK(d->pos == 1);
    CHECK(d->old_len == 0); /* nothing was there */
    CHECK(d->new_len == 1); /* one byte was inserted */
    CHECK(d->cursor_before == 1);
    memcpy(text, "axbc", 4);
    len = apply_span(text, 4, d->pos, d->new_len, d->old_text, d->old_len);
    CHECK(len == 3);
    CHECK(memcmp(text, "abc", 3) == 0);
  }
  CHECK(undo_can_undo() == 0);
  CHECK(undo_can_redo() == 1);

  /* Redo puts it back, with the cursor from after the edit. */
  d = undo_take_redo();
  CHECK(d != NULL);
  if (d) {
    CHECK(d->cursor_after == 2);
    len = apply_span(text, 3, d->pos, d->old_len, d->new_text, d->new_len);
    CHECK(len == 4);
    CHECK(memcmp(text, "axbc", 4) == 0);
  }
  CHECK(undo_can_undo() == 1);
  CHECK(undo_can_redo() == 0); /* taking the redo moved it back to undo */

  /* A new edit after an undo abandons the redo path. */
  undo_reset();
  undo_record("a", 1, "ab", 2, 0, -1, 0, 1, -1, 0);
  undo_take_undo(); /* now redo has one entry */
  CHECK(undo_can_redo() == 1);
  undo_record("a", 1, "az", 2, 0, -1, 0, 1, -1, 0);
  CHECK(undo_can_redo() == 0);

  /* The ring holds UNDO_MAX edits and drops the oldest beyond that. */
  undo_reset();
  char cur[128] = "";
  int curlen = 0;
  for (int i = 0; i < UNDO_MAX + 10; i++) {
    char next[128];
    memcpy(next, cur, (size_t)curlen);
    next[curlen] = 'a';
    undo_record(cur, curlen, next, curlen + 1, curlen, -1, 0, curlen + 1, -1, 0);
    memcpy(cur, next, (size_t)curlen + 1);
    curlen++;
  }
  int steps = 0;
  while (undo_can_undo()) {
    d = undo_take_undo();
    curlen = apply_span(cur, curlen, d->pos, d->new_len, d->old_text,
                        d->old_len);
    steps++;
  }
  CHECK(steps == UNDO_MAX);       /* exactly the retained depth */
  CHECK(curlen == 10);            /* the 10 oldest edits are no longer undoable */

  /*
   * Model check: run a random sequence of edits through the history, then undo
   * every one of them and confirm the text walks back through exactly the
   * states it came from - and that redoing walks forward to the same place.
   */
  undo_reset();
  char states[24][80];
  int lens[24];
  char t[80] = "start\n bx lr\n";
  int tl = 13;
  unsigned seed = 987654321u;
  memcpy(states[0], t, (size_t)tl);
  lens[0] = tl;

  int n = 20;
  for (int i = 1; i <= n; i++) {
    char nt[80];
    int nl;
    seed = seed * 1103515245u + 12345u;
    int at = (int)((seed >> 9) % (unsigned)(tl + 1));
    if (((seed >> 5) & 1) && tl > 0) { /* delete a byte */
      if (at >= tl)
        at = tl - 1;
      memcpy(nt, t, (size_t)at);
      memcpy(nt + at, t + at + 1, (size_t)(tl - at - 1));
      nl = tl - 1;
    } else { /* insert a byte */
      memcpy(nt, t, (size_t)at);
      nt[at] = (char)('a' + (seed >> 17) % 26u);
      memcpy(nt + at + 1, t + at, (size_t)(tl - at));
      nl = tl + 1;
    }
    undo_record(t, tl, nt, nl, at, -1, 0, at, -1, 0);
    memcpy(t, nt, (size_t)nl);
    tl = nl;
    memcpy(states[i], t, (size_t)tl);
    lens[i] = tl;
  }

  int bad = 0;
  for (int i = n; i >= 1; i--) {
    d = undo_take_undo();
    if (!d) {
      bad++;
      break;
    }
    tl = apply_span(t, tl, d->pos, d->new_len, d->old_text, d->old_len);
    if (tl != lens[i - 1] || memcmp(t, states[i - 1], (size_t)tl) != 0)
      bad++;
  }
  CHECK(bad == 0); /* undo walked back through every original state */

  bad = 0;
  for (int i = 1; i <= n; i++) {
    d = undo_take_redo();
    if (!d) {
      bad++;
      break;
    }
    tl = apply_span(t, tl, d->pos, d->old_len, d->new_text, d->new_len);
    if (tl != lens[i] || memcmp(t, states[i], (size_t)tl) != 0)
      bad++;
  }
  CHECK(bad == 0); /* and redo walked forward through the same states */

  undo_reset();
}

/* ================================================================ */
/* asmdiag  (nasm JSON diagnostics consumer)                        */
/* ================================================================ */

/* Write `content` to a fresh temp file; returns 1 and fills path_out. */
static int write_tmp(const char *content, char *path_out) {
  strcpy(path_out, "/tmp/nstudio_diagXXXXXX");
  int fd = mkstemp(path_out);
  if (fd < 0)
    return 0;
  FILE *f = fdopen(fd, "w");
  if (!f) {
    close(fd);
    return 0;
  }
  fputs(content, f);
  fclose(f);
  return 1;
}

static void test_asmdiag(void) {
  printf("asmdiag\n");

  /* Two diagnostics.  The first carries nested "related" and
     "include_stack" arrays whose own line/col MUST NOT leak into the
     top-level fields - this exercises the skip-nested-array logic.  The
     second's message contains a ']' that must not be mistaken for the end
     of an array. */
  static const char *json =
      "[\n"
      "  {\"severity\":\"error\",\"code\":\"E100\","
      "\"file\":\"/documents/test.asm.tns\","
      "\"line\":24,\"col\":2,\"end_col\":9,"
      "\"message\":\"This instruction (name:BOGUSOP, flags:) is unknown\","
      "\"source_line\":\" bogusop r3\",\"expanded_from\":\"\","
      "\"related\":[{\"file\":\"a.asm\",\"line\":1,\"col\":1,"
      "\"end_col\":2,\"message\":\"first defined here\"}],"
      "\"include_stack\":[{\"file\":\"inc.asm\",\"line\":5}]},\n"
      "  {\"severity\":\"warning\",\"code\":\"\","
      "\"file\":\"/documents/test.asm.tns\","
      "\"line\":-1,\"col\":0,\"end_col\":0,"
      "\"message\":\"brackets ] inside a string must not end an array\","
      "\"source_line\":\"\",\"expanded_from\":\"\","
      "\"related\":[],\"include_stack\":[]}\n"
      "]\n";

  AsmDiag out[ASMDIAG_MAX];
  char path[64];

  CHECK(write_tmp(json, path));
  int n = asmdiag_parse_file(path, out, ASMDIAG_MAX);
  unlink(path);

  CHECK(n == 2);
  if (n == 2) {
    /* top-level fields survive the nested arrays intact */
    CHECK(out[0].severity == ADIAG_ERROR);
    CHECK(out[0].line == 24);
    CHECK(out[0].col == 2);
    CHECK(out[0].end_col == 9);
    CHECK(strcmp(out[0].code, "E100") == 0);
    CHECK(strcmp(out[0].file, "/documents/test.asm.tns") == 0);
    CHECK(strstr(out[0].message, "BOGUSOP") != NULL);

    CHECK(out[1].severity == ADIAG_WARNING);
    CHECK(out[1].line == -1);
    CHECK(strstr(out[1].message, "brackets") != NULL);

    /* nested related / include_stack are now stored, not skipped */
    CHECK(out[0].related_count == 1);
    CHECK(out[0].related_truncated == 0);
    CHECK(strcmp(out[0].related[0].file, "a.asm") == 0);
    CHECK(out[0].related[0].line == 1);
    CHECK(out[0].related[0].col == 1);
    CHECK(out[0].related[0].end_col == 2);
    CHECK(strcmp(out[0].related[0].message, "first defined here") == 0);

    CHECK(out[0].include_count == 1);
    CHECK(out[0].include_truncated == 0);
    CHECK(strcmp(out[0].include_stack[0].file, "inc.asm") == 0);
    CHECK(out[0].include_stack[0].line == 5);

    /* empty arrays yield empty, untruncated collections */
    CHECK(out[1].related_count == 0);
    CHECK(out[1].include_count == 0);
    CHECK(out[1].related_truncated == 0);
    CHECK(out[1].include_truncated == 0);

    /* first-for-file: the same file, never one that only shares its name */
    CHECK(asmdiag_first_for_file(out, n, "/documents/test.asm.tns") == 0);
    CHECK(asmdiag_first_for_file(out, n, "/other/dir/test.asm.tns") == -1);
    CHECK(asmdiag_first_for_file(out, n, "nope.asm.tns") == -1);

    /* the path matcher shared with related locations / include frames */
    CHECK(asmdiag_same_file("/documents/test.asm.tns",
                            "/documents/test.asm.tns") == 1);
    CHECK(asmdiag_same_file("test.asm.tns", "/other/test.asm.tns") == 0);
    CHECK(asmdiag_same_file("/documents/sub/main.asm.tns",
                            "/documents/main.asm.tns") == 0);
    CHECK(asmdiag_same_file("/a/x.asm.tns", "/a/y.asm.tns") == 0);
    CHECK(asmdiag_same_file(NULL, "/a/x.asm.tns") == 0);
    /* ...after normalising both sides, as nasm joins INCLUDE paths verbatim */
    CHECK(asmdiag_same_file("/documents/p/sub/../inc.asm.tns",
                            "/documents/p/inc.asm.tns") == 1);
    CHECK(asmdiag_same_file("/documents/p/./inc.asm.tns",
                            "//documents/p//inc.asm.tns") == 1);
    CHECK(asmdiag_same_file("/../documents/x.tns", "/documents/x.tns") == 1);
    CHECK(asmdiag_same_file("../a/x.tns", "a/x.tns") == 0);
    CHECK(asmdiag_same_file("a/b/../../x.tns", "x.tns") == 1);
    CHECK(strcmp(asmdiag_base_name("/a/b/c.asm.tns"), "c.asm.tns") == 0);
    CHECK(strcmp(asmdiag_base_name("bare.tns"), "bare.tns") == 0);
    CHECK(strcmp(asmdiag_base_name(NULL), "") == 0);

    /* the underlying in-file predicate (same file, line >= 1) */
    CHECK(asmdiag_in_file(&out[0], "/documents/test.asm.tns") == 1);
    CHECK(asmdiag_in_file(&out[0], "/other/dir/test.asm.tns") == 0);
    CHECK(asmdiag_in_file(&out[1], "/documents/test.asm.tns") == 0); /* line -1 */
    CHECK(asmdiag_in_file(&out[0], "nope.asm.tns") == 0);
  }

  /* locate: on its own line, else at the INCLUDE that reached its file */
  {
    AsmDiag d;
    int line = 0, col = 0;
    memset(&d, 0, sizeof(d));
    strcpy(d.file, "/documents/p/inc.asm.tns");
    d.line = 7;
    d.col = 5;
    d.include_count = 2; /* main includes mid, mid includes inc */
    strcpy(d.include_stack[0].file, "/documents/p/main.asm.tns");
    d.include_stack[0].line = 3;
    strcpy(d.include_stack[1].file, "/documents/p/mid.asm.tns");
    d.include_stack[1].line = 9;

    CHECK(asmdiag_locate(&d, "/documents/p/inc.asm.tns", &line, &col) ==
          ASMDIAG_AT_LINE);
    CHECK(line == 7 && col == 5);
    CHECK(asmdiag_locate(&d, "/documents/p/main.asm.tns", &line, &col) ==
          ASMDIAG_AT_INCLUDE);
    CHECK(line == 3 && col == 0);
    /* the innermost frame in the open file wins */
    CHECK(asmdiag_locate(&d, "/documents/p/mid.asm.tns", &line, &col) ==
          ASMDIAG_AT_INCLUDE);
    CHECK(line == 9);
    CHECK(asmdiag_locate(&d, "/documents/other.asm.tns", &line, &col) ==
          ASMDIAG_NOWHERE);

    /* no line of its own (an include cycle): only its INCLUDE can be shown */
    d.line = -1;
    strcpy(d.file, "/documents/p/main.asm.tns");
    CHECK(asmdiag_locate(&d, "/documents/p/main.asm.tns", &line, &col) ==
          ASMDIAG_AT_INCLUDE);
    CHECK(line == 3);
    d.include_count = 0;
    CHECK(asmdiag_locate(&d, "/documents/p/main.asm.tns", &line, &col) ==
          ASMDIAG_NOWHERE);
  }

  /* Over-long related / include_stack truncate gracefully: the caps are
     honoured, the flags are set, order is preserved and the primary
     diagnostic (and the keys after the arrays) survive intact. */
  static const char *json_trunc =
      "[{\"severity\":\"error\",\"code\":\"E1\",\"file\":\"deep.asm\","
      "\"line\":3,\"col\":1,\"end_col\":2,"
      "\"related\":["
      "{\"file\":\"r0\",\"line\":10,\"col\":1,\"end_col\":2,\"message\":\"m0\"},"
      "{\"file\":\"r1\",\"line\":11,\"col\":1,\"end_col\":2,\"message\":\"m1\"},"
      "{\"file\":\"r2\",\"line\":12,\"col\":1,\"end_col\":2,\"message\":\"m2\"},"
      "{\"file\":\"r3\",\"line\":13,\"col\":1,\"end_col\":2,\"message\":\"m3\"},"
      "{\"file\":\"r4\",\"line\":14,\"col\":1,\"end_col\":2,\"message\":\"m4\"}],"
      "\"include_stack\":["
      "{\"file\":\"i0\",\"line\":1},{\"file\":\"i1\",\"line\":2},"
      "{\"file\":\"i2\",\"line\":3},{\"file\":\"i3\",\"line\":4},"
      "{\"file\":\"i4\",\"line\":5},{\"file\":\"i5\",\"line\":6},"
      "{\"file\":\"i6\",\"line\":7},{\"file\":\"i7\",\"line\":8}],"
      "\"message\":\"after the arrays\"}]\n";

  CHECK(write_tmp(json_trunc, path));
  int tn = asmdiag_parse_file(path, out, ASMDIAG_MAX);
  unlink(path);

  CHECK(tn == 1);
  if (tn == 1) {
    /* the primary diagnostic is preserved, including a key that follows the
       nested arrays (so the arrays were consumed to their exact end) */
    CHECK(out[0].line == 3);
    CHECK(strcmp(out[0].file, "deep.asm") == 0);
    CHECK(strcmp(out[0].message, "after the arrays") == 0);

    CHECK(out[0].related_count == ASMDIAG_MAX_RELATED);
    CHECK(out[0].related_truncated == 1);
    CHECK(strcmp(out[0].related[0].file, "r0") == 0); /* order preserved */
    CHECK(out[0].related[ASMDIAG_MAX_RELATED - 1].line == 10 +
                                                          ASMDIAG_MAX_RELATED -
                                                          1);

    CHECK(out[0].include_count == ASMDIAG_MAX_INCLUDE);
    CHECK(out[0].include_truncated == 1);
    CHECK(strcmp(out[0].include_stack[0].file, "i0") == 0); /* outermost 1st */
    CHECK(out[0].include_stack[ASMDIAG_MAX_INCLUDE - 1].line ==
          ASMDIAG_MAX_INCLUDE);
  }

  /* clean assemble: "[]" -> zero diagnostics */
  CHECK(write_tmp("[]\n", path));
  CHECK(asmdiag_parse_file(path, out, ASMDIAG_MAX) == 0);
  unlink(path);

  /* absent file -> -1 (distinct from a clean, empty batch) */
  CHECK(asmdiag_parse_file("/tmp/nstudio_no_such_diag_file_zzz", out,
                           ASMDIAG_MAX) == -1);

  /* a byte nasm escaped as \u00XX (not valid UTF-8, e.g. a Latin-1 name) comes
     back as that byte, so the path still matches; UTF-8 passes through, and
     other escapes that cannot be shown become '?' */
  CHECK(write_tmp("[{\"file\":\"/documents/caf\\u00e9.asm.tns\",\"line\":1,"
                  "\"message\":\"na\xc3\xafve \\u0001\"}]\n",
                  path));
  CHECK(asmdiag_parse_file(path, out, ASMDIAG_MAX) == 1);
  CHECK(strcmp(out[0].file, "/documents/caf\xe9.asm.tns") == 0);
  CHECK(asmdiag_in_file(&out[0], "/documents/caf\xe9.asm.tns") == 1);
  CHECK(strcmp(out[0].message, "na\xc3\xafve ?") == 0);
  unlink(path);

  /* first-for-file honours the line >= 1 guard even on a file match */
  AsmDiag one;
  memset(&one, 0, sizeof(one));
  strcpy(one.file, "only.asm.tns");
  one.severity = ADIAG_ERROR;
  one.line = -1;
  CHECK(asmdiag_first_for_file(&one, 1, "only.asm.tns") == -1);
  one.line = 7;
  CHECK(asmdiag_first_for_file(&one, 1, "only.asm.tns") == 0);

  /* build outcome: success needs exit status 0 AND an empty batch */
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_ASSEMBLED, 0) == ASMBUILD_OK);
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_ERRORS, 2) == ASMBUILD_ERRORS);
  /* an nasm that predates exit statuses returns 0 even when it fails */
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_ASSEMBLED, 2) == ASMBUILD_ERRORS);
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_ASSEMBLED, -1) == ASMBUILD_UNKNOWN);
  /* a failure whose batch is empty or missing is still a failure */
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_ERRORS, 0) == ASMBUILD_FAILED);
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_ERRORS, -1) == ASMBUILD_FAILED);
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_NOT_RUN, -1) == ASMBUILD_NOT_RUN);
  CHECK(asmdiag_build_outcome(ASMDIAG_EXIT_NO_REPORT, -1) ==
        ASMBUILD_NO_REPORT);
  CHECK(asmdiag_build_outcome(ASMDIAG_NL_CANNOT_RUN, -1) ==
        ASMBUILD_NOT_STARTED);
  CHECK(asmdiag_build_outcome(ASMDIAG_NL_DECLINED, -1) == ASMBUILD_DECLINED);
  /* a status this nStudio does not know is never taken for success */
  CHECK(asmdiag_build_outcome(42, 0) == ASMBUILD_FAILED);
}

/* ================================================================ */
/* asmlang + project  (the program and its symbols)                 */
/* ================================================================ */
/* The roles asmlang_classify gives `line`, one letter per character:
   . text, K keyword, R register, N number, L label, C comment, D directive,
   S string.  In a static buffer. */
static const char *roles_of(const char *line) {
  static char out[160];
  unsigned char roles[160];
  int len = (int)strlen(line);
  memset(roles, 0xEE, sizeof(roles)); /* a role left unset shows as '?' */
  asmlang_classify(line, len, roles);
  for (int i = 0; i < len; i++)
    out[i] = roles[i] <= LANG_STRING ? ".KRNLCDS"[roles[i]] : '?';
  out[len] = '\0';
  return out;
}

static void test_asmlang_lines(void) {
  printf("asmlang lines\n");

  /* ---- what each character of a line is ---- */
  CHECK(strcmp(roles_of(""), "") == 0);
  CHECK(strcmp(roles_of("loop    mov r0, #0x10 ; hi"),
               "LLLL....KKK.RR..NNNNN.CCCC") == 0);
  /* a ';' inside quotes is not a comment.  (DCB reads as an instruction:
     nasm's tables list the directives among the operation names, and an
     operation name is looked for first.) */
  CHECK(strcmp(roles_of("    DCB \"a;b\", 'c'  ; x"),
               "....KKK.SSSSS..SSS..CCC") == 0);
  /* an unterminated string runs to the end of the line */
  CHECK(strcmp(roles_of("    DCB \"abc ; x"), "....KKK.SSSSSSSS") == 0);
  /* brackets are plain text (the renderer colours them by depth), and a
     number stops at the bracket that closes it */
  CHECK(strcmp(roles_of("    ldr r0, [r1, #4]!"), "....KKK.RR...RR..NN..") ==
        0);
  /* condition and flag suffixes in either order, and shift names */
  CHECK(strcmp(roles_of("    addeqs r0, r0, lsl #2"),
               "....KKKKKK.RR..RR..KKK.NN") == 0);
  CHECK(strcmp(roles_of("    ADDSEQ R0, R0, RRX"), "....KKKKKK.RR..RR..KKK") ==
        0);
  /* a label is a word in column 0 that is no keyword; elsewhere a name is
     just text */
  CHECK(strcmp(roles_of("mov"), "KKK") == 0);
  CHECK(strcmp(roles_of("total EQU 5"), "LLLLL.KKK.N") == 0);
  CHECK(strcmp(roles_of("    b total"), "....K......") == 0);
  CHECK(strcmp(roles_of("_x"), "..") == 0);
  /* numbers: digit-led literals and anything after '#' */
  CHECK(strcmp(roles_of("    DCD 0x1F, 12, #name"), "....KKK.NNNN..NN..NNNNN") ==
        0);
  /* a comment takes the rest of the line */
  CHECK(strcmp(roles_of("; mov r0, \"x\""), "CCCCCCCCCCCCC") == 0);
  /* only the first `len` characters are read, and written */
  {
    unsigned char roles[8];
    memset(roles, 0xEE, sizeof(roles));
    asmlang_classify("mov r0", 3, roles);
    CHECK(roles[0] == LANG_KEYWORD && roles[2] == LANG_KEYWORD);
    CHECK(roles[3] == 0xEE);
  }

  /* ---- the number of a SWI/SVC ---- */
  long num = -1;
  CHECK(asmlang_swi_number("    swi #0x200001", 17, &num) && num == 0x200001);
  CHECK(asmlang_swi_number("    SVC 5 ; exit", 16, &num) && num == 5);
  CHECK(asmlang_swi_number("lbl swi #12", 11, &num) && num == 12);
  CHECK(!asmlang_swi_number("    swi", 7, &num));
  CHECK(!asmlang_swi_number("    swi r0", 10, &num));
  CHECK(!asmlang_swi_number("    mov r0, #1", 14, &num));
  CHECK(!asmlang_swi_number("    ; swi 3", 11, &num));
  CHECK(!asmlang_swi_number("    swix 3", 10, &num));
  CHECK(!asmlang_swi_number("", 0, &num));

  /* ---- what a branch jumps to ---- */
  char name[16];
  int why = -1;
  CHECK(asmlang_branch_target("    bl helper ; call", name, sizeof(name),
                              &why) == LANG_JUMP_NAME);
  CHECK(strcmp(name, "helper") == 0);
  CHECK(asmlang_branch_target("\tBNE loop", name, sizeof(name), &why) ==
        LANG_JUMP_NAME);
  CHECK(strcmp(name, "loop") == 0);
  /* a register is no label, and no operand is no target */
  CHECK(asmlang_branch_target("    bx lr", name, sizeof(name), &why) ==
        LANG_JUMP_WHY);
  CHECK(why == 1);
  CHECK(asmlang_branch_target("    b", name, sizeof(name), &why) ==
        LANG_JUMP_WHY);
  CHECK(why == 0);
  CHECK(asmlang_branch_target("    b ; nowhere", name, sizeof(name), &why) ==
        LANG_JUMP_WHY);
  CHECK(why == 0);
  /* only a line that starts with a branch: not one with a label first, nor
     any other instruction */
  CHECK(asmlang_branch_target("    mov r0, r1", name, sizeof(name), &why) ==
        LANG_JUMP_NONE);
  CHECK(asmlang_branch_target("loop b loop", name, sizeof(name), &why) ==
        LANG_JUMP_NONE);
  CHECK(asmlang_branch_target("", name, sizeof(name), &why) == LANG_JUMP_NONE);
  /* a name too long is cut to fit, never overrun */
  char small[4] = "###";
  CHECK(asmlang_branch_target("    b helper", small, sizeof(small), &why) ==
        LANG_JUMP_NAME);
  CHECK(strcmp(small, "hel") == 0);
}

static void test_asmlang(void) {
  printf("asmlang\n");
  char out[16];

  /* a label is a word in column 0 that is not a keyword */
  CHECK(asmlang_label_def("loop", out, sizeof(out)) == 4);
  CHECK(strcmp(out, "loop") == 0);
  CHECK(asmlang_label_def("x1_y EQU 5 ; c", out, sizeof(out)) == 4);
  CHECK(strcmp(out, "x1_y") == 0);
  CHECK(asmlang_label_def("    mov r0, #1", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("mov r0, #1", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("addeqs r0, r0, r0", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("r0", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("lsl", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("ALIGN", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("_under", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("", out, sizeof(out)) == 0);
  CHECK(asmlang_label_def("a_name_far_too_long", out, sizeof(out)) == 0);

  /* a mention is a whole word, case and all, before the comment */
  CHECK(asmlang_mentions("    b loop", "loop"));
  CHECK(asmlang_mentions("loop", "loop")); /* its definition too */
  CHECK(asmlang_mentions("    ldr r0, [r1, #loop+4]", "loop"));
  CHECK(!asmlang_mentions("    b loopback", "loop"));
  CHECK(!asmlang_mentions("    b LOOP", "loop"));
  CHECK(!asmlang_mentions("    b xloop", "loop"));
  CHECK(!asmlang_mentions("    bx lr ; back to loop", "loop"));
}

/* Write `text` to dir/rel. */
static void put_file(const char *dir, const char *rel, const char *text) {
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", dir, rel);
  FILE *f = fopen(path, "wb");
  if (f) {
    fputs(text, f);
    fclose(f);
  }
}

typedef struct {
  int n, stop_after;
  int file[8], line[8];
} RefLog;

static int log_ref(void *ctx, int file, int line, const char *text) {
  RefLog *r = ctx;
  (void)text;
  if (r->n < 8) {
    r->file[r->n] = file;
    r->line[r->n] = line;
  }
  r->n++;
  return r->stop_after == 0 || r->n < r->stop_after;
}

/* Every symbol belongs to a file of the program, in file order. */
static int project_consistent(const Project *p) {
  for (int i = 0; i < p->nsyms; i++) {
    if (p->syms[i].file < 0 || p->syms[i].file >= p->nfiles)
      return 0;
    if (i > 0 && p->syms[i].file < p->syms[i - 1].file)
      return 0;
  }
  return 1;
}

static void test_project(void) {
  printf("project\n");

  char dir[] = "/tmp/nstudio_projXXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  char lib[64], path[128], want[128];
  snprintf(lib, sizeof(lib), "%s/lib", dir);
  mkdir(lib, 0700);

  /* main includes util, which includes gfx; main's own INCLUDE of gfx, the
     second INCLUDE of util and gfx's INCLUDE back to main are each read once
     only, and a missing file is skipped.  The file beside them that nothing
     includes is never read. */
  put_file(dir, "main.asm.tns",
           "main\n    bl helper\n    INCLUDE lib/util.inc\n"
           "    INCLUDE gfx.inc\n    INCLUDE missing.inc\n"
           "    INCLUDE lib/util.inc\n    bx lr\ncounter\n    DCD 0\n");
  put_file(dir, "lib/util.inc",
           "helper\n    adr r0, counter\n    INCLUDE ../gfx.inc\n    bx lr\n");
  put_file(dir, "gfx.inc", "draw\n    INCLUDE main.asm.tns\n    bx lr\n");
  put_file(dir, "other.asm.tns", "other\n");

  Project p;
  project_init(&p, &asmlang_project);
  snprintf(path, sizeof(path), "%s/./main.asm.tns", dir);
  CHECK(project_open(&p, path) == 1);
  CHECK(p.nfiles == 3);
  snprintf(want, sizeof(want), "%s/main.asm.tns", dir);
  CHECK(project_root(&p) && strcmp(project_root(&p), want) == 0);
  snprintf(want, sizeof(want), "%s/lib/util.inc", dir);
  CHECK(strcmp(project_path(&p, 1), want) == 0);
  CHECK(p.files[1].includer == 0 && p.files[1].line == 3);
  snprintf(want, sizeof(want), "%s/gfx.inc", dir);
  CHECK(strcmp(project_path(&p, 2), want) == 0);
  CHECK(p.files[2].includer == 1 && p.files[2].line == 3);
  CHECK(project_consistent(&p));

  /* the same file, however it is written */
  snprintf(path, sizeof(path), "%s/lib/../gfx.inc", dir);
  CHECK(project_find_file(&p, path) == 2);
  snprintf(path, sizeof(path), "%s/other.asm.tns", dir);
  CHECK(project_find_file(&p, path) == -1);

  /* symbols of every file, found in program order */
  int f, line;
  CHECK(project_find_symbol(&p, "counter", -1, &f, &line));
  CHECK(f == 0 && line == 8);
  CHECK(project_find_symbol(&p, "helper", -1, &f, &line));
  CHECK(f == 1 && line == 1);
  CHECK(project_find_symbol(&p, "draw", -1, &f, &line));
  CHECK(f == 2 && line == 1);
  CHECK(!project_find_symbol(&p, "counter", 0, &f, &line)); /* skipped */
  CHECK(!project_find_symbol(&p, "other", -1, &f, &line));
  CHECK(!project_find_symbol(&p, "Counter", -1, &f, &line));

  /* references, file by file */
  RefLog r;
  memset(&r, 0, sizeof(r));
  CHECK(project_find_refs(&p, "counter", -1, log_ref, &r) == 2);
  CHECK(r.file[0] == 0 && r.line[0] == 8);
  CHECK(r.file[1] == 1 && r.line[1] == 2);
  memset(&r, 0, sizeof(r));
  CHECK(project_find_refs(&p, "counter", 0, log_ref, &r) == 1);
  CHECK(r.file[0] == 1);
  memset(&r, 0, sizeof(r));
  r.stop_after = 1;
  CHECK(project_find_refs(&p, "helper", -1, log_ref, &r) == 1);

  /* a save that changes only symbols replaces that file's, in place */
  put_file(dir, "lib/util.inc",
           "helper\nhelper2\n    adr r0, counter\n    INCLUDE ../gfx.inc\n");
  snprintf(path, sizeof(path), "%s/lib/util.inc", dir);
  CHECK(project_file_saved(&p, path) == 1);
  CHECK(p.nfiles == 3);
  CHECK(project_find_symbol(&p, "helper2", -1, &f, &line));
  CHECK(f == 1 && line == 2);
  CHECK(project_find_symbol(&p, "counter", -1, &f, &line) && f == 0);
  CHECK(project_find_symbol(&p, "draw", -1, &f, &line) && f == 2);
  CHECK(project_consistent(&p));

  /* one that changes what it includes reads the program again */
  put_file(dir, "lib/extra.inc", "extra\n");
  put_file(dir, "lib/util.inc", "helper\n    INCLUDE extra.inc\n");
  CHECK(project_file_saved(&p, path) == 1);
  CHECK(p.nfiles == 4);
  snprintf(want, sizeof(want), "%s/lib/extra.inc", dir);
  CHECK(p.nfiles > 2 && strcmp(project_path(&p, 2), want) == 0);
  snprintf(want, sizeof(want), "%s/gfx.inc", dir);
  CHECK(p.nfiles > 3 && strcmp(project_path(&p, 3), want) == 0); /* now via main */
  CHECK(p.nfiles > 3 && p.files[3].includer == 0 && p.files[3].line == 4);
  CHECK(project_find_symbol(&p, "extra", -1, &f, &line) && f == 2);
  CHECK(!project_find_symbol(&p, "helper2", -1, &f, &line));
  CHECK(project_consistent(&p));

  /* a file outside the program is none of its business */
  snprintf(path, sizeof(path), "%s/other.asm.tns", dir);
  CHECK(project_file_saved(&p, path) == 0);

  /* line numbers survive CRLF and a line longer than any buffer */
  static char longline[6000];
  memset(longline, 'x', sizeof(longline) - 1);
  longline[0] = ';';
  FILE *lf = fopen(want, "wb"); /* gfx.inc */
  if (lf) {
    fprintf(lf, "first\r\n%s\r\nthird\r\n    INCLUDE lib/extra.inc\r\n",
            longline);
    fclose(lf);
  }
  CHECK(project_file_saved(&p, want) == 1);
  CHECK(project_find_symbol(&p, "third", -1, &f, &line));
  CHECK(f == 3 && line == 3);
  CHECK(p.nfiles == 4); /* extra.inc was already in */

  /* a new file is a program of its own, with nothing indexed yet */
  snprintf(path, sizeof(path), "%s/new.asm.tns", dir);
  CHECK(project_open(&p, path) == 1);
  CHECK(p.nfiles == 1 && p.nsyms == 0);
  CHECK(project_find_file(&p, path) == 0);

  project_close(&p);
  CHECK(project_root(&p) == NULL);

  const char *made[] = {"main.asm.tns", "lib/util.inc", "lib/extra.inc",
                        "gfx.inc", "other.asm.tns"};
  for (int i = 0; i < 5; i++) {
    snprintf(path, sizeof(path), "%s/%s", dir, made[i]);
    unlink(path);
  }
  rmdir(lib);
  rmdir(dir);
}

/* Files a diagnostic mentions are named from the open file's folder, so two
   files sharing a name never read the same. */
static void test_relative_path(void) {
  printf("relative_path\n");
  const char *from = "/documents/p/main.asm.tns";
  char out[64];

  asmdiag_relative_path("/documents/p/inc.asm.tns", from, out, sizeof(out));
  CHECK(strcmp(out, "inc.asm.tns") == 0);
  asmdiag_relative_path("/documents/p/sub/main.asm.tns", from, out,
                        sizeof(out));
  CHECK(strcmp(out, "sub/main.asm.tns") == 0);
  asmdiag_relative_path("/documents/lib/bad.inc", from, out, sizeof(out));
  CHECK(strcmp(out, "../lib/bad.inc") == 0);
  /* nasm's unresolved ".." are resolved first */
  asmdiag_relative_path("/documents/p/inc/../lib/a.inc", from, out,
                        sizeof(out));
  CHECK(strcmp(out, "lib/a.inc") == 0);
  /* a name that merely starts like a folder is not inside it */
  asmdiag_relative_path("/documents/pp/a.inc", from, out, sizeof(out));
  CHECK(strcmp(out, "../pp/a.inc") == 0);
  /* climbing far is longer than the path itself */
  asmdiag_relative_path("/x.inc", "/documents/a/b/c/m.asm", out, sizeof(out));
  CHECK(strcmp(out, "/x.inc") == 0);
  asmdiag_relative_path("/a/x.inc", "/m.asm", out, sizeof(out));
  CHECK(strcmp(out, "a/x.inc") == 0);
  /* relative paths work alike; mixed kinds cannot be compared */
  asmdiag_relative_path("sub/a.inc", "main.asm", out, sizeof(out));
  CHECK(strcmp(out, "sub/a.inc") == 0);
  asmdiag_relative_path("/documents/p/sub/a.inc", "main.asm", out,
                        sizeof(out));
  CHECK(strcmp(out, "a.inc") == 0);
  /* too long for `out`: the base name */
  asmdiag_relative_path("/documents/p/a-folder-name/b-folder-name/x.inc",
                        from, out, 24);
  CHECK(strcmp(out, "x.inc") == 0);
}

/* A results report (nasm 1.3, --report=2), and the bare array nasm 1.2
   writes, read through the same call. */
static void test_asmreport(void) {
  printf("asmreport\n");

  /* keys in any order, unknown ones (scalar and nested) skipped, the
     diagnostics array read exactly as a bare one is */
  static const char *report =
      "{\n"
      "  \"version\": 2,\n"
      "  \"future\": {\"a\": [1, \"}\"]},\n"
      "  \"status\": \"errors\",\n"
      "  \"diagnostics\": [\n"
      "    {\"severity\":\"error\",\"code\":\"syntax\",\"file\":\"/d/m.asm\","
      "\"line\":3,\"col\":5,\"end_col\":9,\"message\":\"bad ] here\","
      "\"source_line\":\"\",\"expanded_from\":\"\",\"related\":[],"
      "\"include_stack\":[]},\n"
      "    {\"severity\":\"error\",\"code\":\"syntax\",\"file\":\"/d/m.asm\","
      "\"line\":4,\"col\":5,\"end_col\":9,\"message\":\"again\","
      "\"source_line\":\"\",\"expanded_from\":\"\",\"related\":[],"
      "\"include_stack\":[]}\n"
      "  ],\n"
      "  \"output\": \"/d/m.tns\",\n"
      "  \"format\": \"prg\",\n"
      "  \"code_size\": 0,\n"
      "  \"errors\": 700,\n"
      "  \"warnings\": 3\n"
      "}\n";

  AsmDiag out[ASMDIAG_MAX];
  AsmReport rep;
  char path[64];

  CHECK(write_tmp(report, path));
  int n = asmdiag_parse_report(path, &rep, out, ASMDIAG_MAX);
  unlink(path);
  CHECK(n == 2);
  CHECK(rep.version == 2);
  CHECK(rep.status == ASMRUN_ERRORS);
  CHECK(strcmp(rep.output, "/d/m.tns") == 0);
  CHECK(strcmp(rep.format, "prg") == 0);
  CHECK(rep.errors == 700 && rep.warnings == 3);
  CHECK(out[0].line == 3 && strcmp(out[0].message, "bad ] here") == 0);
  CHECK(out[1].line == 4);
  /* the batch is capped as before, the counts are not */
  CHECK(write_tmp(report, path));
  n = asmdiag_parse_report(path, &rep, out, 1);
  unlink(path);
  CHECK(n == 1 && rep.errors == 700 && strcmp(rep.output, "/d/m.tns") == 0);

  /* a clean build */
  CHECK(write_tmp("{\"version\":2,\"status\":\"assembled\",\"output\":"
                  "\"/d/m.tns\",\"format\":\"zehn\",\"code_size\":48,"
                  "\"errors\":0,\"warnings\":0,\"diagnostics\":[]}",
                  path));
  n = asmdiag_parse_report(path, &rep, out, ASMDIAG_MAX);
  unlink(path);
  CHECK(n == 0 && rep.status == ASMRUN_ASSEMBLED && rep.code_size == 48);
  CHECK(strcmp(rep.format, "zehn") == 0);

  /* nasm 1.2's bare array: version 1, nothing else known */
  CHECK(write_tmp("[]\n", path));
  n = asmdiag_parse_report(path, &rep, out, ASMDIAG_MAX);
  unlink(path);
  CHECK(n == 0 && rep.version == 1 && rep.status == ASMRUN_UNKNOWN);
  CHECK(rep.output[0] == '\0' && rep.errors == 0);

  /* no file at all */
  n = asmdiag_parse_report("/nonexistent/nstudio_diag.json", &rep, out,
                           ASMDIAG_MAX);
  CHECK(n == -1 && rep.version == 0);

  /* a status this nStudio does not know */
  CHECK(write_tmp("{\"version\":3,\"status\":\"exploded\"}", path));
  n = asmdiag_parse_report(path, &rep, out, ASMDIAG_MAX);
  unlink(path);
  CHECK(n == 0 && rep.version == 3 && rep.status == ASMRUN_UNKNOWN);

  /* the outcome: a report is believed over the batch... */
  AsmReport r;
  memset(&r, 0, sizeof(r));
  r.version = 2;
  r.status = ASMRUN_ASSEMBLED;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ASSEMBLED, &r, 0) == ASMBUILD_OK);
  /* warnings do not make a build fail */
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ASSEMBLED, &r, 2) == ASMBUILD_OK);
  /* but the exit status must agree */
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ERRORS, &r, 0) == ASMBUILD_FAILED);
  r.status = ASMRUN_ERRORS;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ERRORS, &r, 3) == ASMBUILD_ERRORS);
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ERRORS, &r, 0) == ASMBUILD_FAILED);
  r.status = ASMRUN_REFUSED;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_NOT_RUN, &r, 0) ==
        ASMBUILD_REFUSED);
  r.status = ASMRUN_CANCELLED;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_NOT_RUN, &r, 0) ==
        ASMBUILD_NOT_RUN);
  /* ...a status it does not know falls back on the exit status... */
  r.status = ASMRUN_UNKNOWN;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ASSEMBLED, &r, 0) == ASMBUILD_OK);
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_NOT_RUN, &r, 0) ==
        ASMBUILD_NOT_RUN);
  /* ...Ndless's own codes win... */
  r.status = ASMRUN_ASSEMBLED;
  CHECK(asmdiag_report_outcome(ASMDIAG_NL_CANNOT_RUN, &r, 0) ==
        ASMBUILD_NOT_STARTED);
  /* ...and without a report it is asmdiag_build_outcome() */
  r.version = 1;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ASSEMBLED, &r, 2) ==
        ASMBUILD_ERRORS);
  r.version = 0;
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ASSEMBLED, &r, -1) ==
        ASMBUILD_UNKNOWN);
  CHECK(asmdiag_report_outcome(ASMDIAG_EXIT_ASSEMBLED, NULL, 0) ==
        ASMBUILD_OK);
}

/* ================================================================ */
/* asmdb  (catalog + syscall lookups)                               */
/* ================================================================ */
static void test_asmdb(void) {
  printf("asmdb\n");

  /* syscall lookup (0x400000 is the emulator debug-alloc entry) */
  const char *name = get_syscall_name(0x400000);
  CHECK(name != NULL && strcmp(name, "NDLSEMU_DEBUG_ALLOC") == 0);
  CHECK(get_syscall_name(-12345) == NULL);

  /* cheatsheet_lookup: exact, case-insensitive, and suffix stripping */
  const MnemInfo *mi = cheatsheet_lookup("mov", 3);
  CHECK(mi != NULL && strcmp(mi->name, "mov") == 0);

  mi = cheatsheet_lookup("MOV", 3);
  CHECK(mi != NULL && strcmp(mi->name, "mov") == 0);

  mi = cheatsheet_lookup("moveq", 5); /* strip condition code */
  CHECK(mi != NULL && strcmp(mi->name, "mov") == 0);

  mi = cheatsheet_lookup("adds", 4); /* strip trailing S */
  CHECK(mi != NULL && strcmp(mi->name, "add") == 0);

  mi = cheatsheet_lookup("addeqs", 6); /* condition code before S */
  CHECK(mi != NULL && strcmp(mi->name, "add") == 0);

  CHECK(cheatsheet_lookup("bogusop", 7) == NULL);
  CHECK(cheatsheet_lookup("frobnicate", 10) == NULL);
  CHECK(cheatsheet_lookup("x", 0) == NULL);  /* wlen <= 0 */
  CHECK(cheatsheet_lookup("aaaaaaaaaaaaaaaa", 16) == NULL); /* wlen >= 16 */
}

/* ================================================================ */
/* fileio  (atomic whole-file replacement)                          */
/* ================================================================ */
static int writer_hello(FILE *f, void *ctx) {
  (void)ctx;
  fputs("hello", f);
  return 1;
}

/* Writes something, then reports failure - the partial content must be
   discarded and the pre-existing file left untouched. */
static int writer_fail(FILE *f, void *ctx) {
  (void)ctx;
  fputs("partial garbage", f);
  return 0;
}

/* Read a whole file into buf (NUL-terminated); returns bytes read, -1 if
   the file could not be opened. */
static int read_all(const char *path, char *buf, int cap) {
  FILE *f = fopen(path, "r");
  if (!f)
    return -1;
  int n = (int)fread(buf, 1, (size_t)cap - 1, f);
  fclose(f);
  buf[n] = '\0';
  return n;
}

static void test_fileio(void) {
  printf("fileio\n");

  char path[64];
  strcpy(path, "/tmp/nstudio_fioXXXXXX");
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  if (fd < 0)
    return;

  /* seed an existing file with known content */
  FILE *seed = fdopen(fd, "w");
  fputs("original", seed);
  fclose(seed);

  char buf[64];

  /* success: the file is replaced with the writer's output */
  CHECK(write_file_atomic(path, writer_hello, NULL) == 1);
  CHECK(read_all(path, buf, sizeof(buf)) == 5);
  CHECK(strcmp(buf, "hello") == 0);

  /* failure: the previous content survives, unchanged */
  CHECK(write_file_atomic(path, writer_fail, NULL) == 0);
  CHECK(read_all(path, buf, sizeof(buf)) == 5);
  CHECK(strcmp(buf, "hello") == 0);

  /* and no temporary is left behind */
  char tmp[80];
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  FILE *leftover = fopen(tmp, "r");
  CHECK(leftover == NULL);
  if (leftover)
    fclose(leftover);

  unlink(path);
}

/* buf_diff_span_gap() must agree with buf_diff_span() on the same bytes: it is
   the version the undo history actually uses, so a divergence would record the
   wrong span and corrupt the text on undo.  Driven over random edits with the
   gap parked in a different place each time, since the gap position is exactly
   what the flat version cannot see. */
static void test_textdiff_gap(void) {
  printf("textdiff (gap)\n");

  unsigned seed = 24680u;
  int mismatches = 0;

  for (int step = 0; step < 3000; step++) {
    seed = seed * 1103515245u + 12345u;

    char a[64], b[64];
    int alen = (int)((seed >> 7) % 40u);
    int blen = (int)((seed >> 13) % 40u);
    for (int i = 0; i < alen; i++)
      a[i] = (char)('a' + ((seed >> (i % 13)) & 3));
    for (int i = 0; i < blen; i++)
      b[i] = (char)('a' + ((seed >> (i % 11)) & 3));

    GapBuf g;
    gb_init(&g);
    gb_insert_n(&g, b, blen);
    /* park the gap somewhere arbitrary, which is the whole point */
    gb_move(&g, (int)((seed >> 19) % (unsigned)(blen + 1)));

    int p1, o1, n1, p2, o2, n2;
    buf_diff_span(a, alen, b, blen, &p1, &o1, &n1);
    buf_diff_span_gap(a, alen, &g, &p2, &o2, &n2);
    if (p1 != p2 || o1 != o2 || n1 != n2)
      mismatches++;

    gb_free(&g);
  }
  CHECK(mismatches == 0);
}

/* ================================================================ */
/* Out-of-memory behaviour                                          */
/* ================================================================ */
static void test_alloc_failures(void) {
  printf("allocation failure\n");

  /* undo_record must distinguish "could not record" from "nothing to
     record".  Conflating them is what once let a stale entry be applied to a
     buffer that had moved on, so this is the assertion that guards it. */
  undo_reset();
  fail_alloc_after(0);
  int r = undo_record("abc", 3, "abd", 3, 0, 0, 0, 0, 0, 0);
  fail_alloc_never();
  CHECK(r == -1);
  CHECK(undo_can_undo() == 0); /* and the history is left untouched */

  /* A successful record still works afterwards: the failure left no debris. */
  CHECK(undo_record("abc", 3, "abd", 3, 0, 0, 0, 0, 0, 0) == 1);
  CHECK(undo_can_undo() == 1);
  undo_reset();

  /* gb_insert_n reports the drop and raises the flag rather than writing
     into a gap that was never grown. */
  GapBuf g;
  gb_init(&g);
  gb_inserts(&g, "start\n");
  int len_before = gb_len(&g);
  static char big[8192];
  memset(big, 'x', sizeof(big));
  g_gb_oom = 0;
  fail_alloc_after(0);
  int got = gb_insert_n(&g, big, (int)sizeof(big));
  fail_alloc_never();
  CHECK(got == 0);
  CHECK(g_gb_oom == 1);
  CHECK(gb_len(&g) == len_before); /* contents intact */

  /* The buffer still works once allocation recovers. */
  CHECK(gb_insert(&g, 'x') == 1);
  gb_free(&g);

  /* rebuild_lines indexes what it can and says the table is short, rather
     than dropping lines silently. */
  GapBuf h;
  gb_init(&h);
  for (int i = 0; i < 2000; i++)
    gb_inserts(&h, "x\n");
  lines_free(); /* start from the one-entry fallback so a grow is needed */
  fail_alloc_after(0);
  rebuild_lines(&h);
  fail_alloc_never();
  CHECK(g_lines_truncated == 1);
  CHECK(num_lines >= 1);        /* line 0 always exists */
  CHECK(line_starts[0] == 0);   /* and is readable, never NULL */

  /* Recovering re-indexes the whole file. */
  rebuild_lines(&h);
  CHECK(g_lines_truncated == 0);
  CHECK(num_lines == 2001);
  gb_free(&h);
  lines_free();

  /* asmdiag reports "unavailable" rather than an empty batch, which would
     read as "assembled cleanly". */
  char path[64];
  CHECK(write_tmp("[{\"severity\":\"error\",\"file\":\"a\",\"line\":1}]\n", path));
  AsmDiag out[4];
  fail_alloc_after(0);
  int n = asmdiag_parse_file(path, out, 4);
  fail_alloc_never();
  CHECK(n == -1);
  /* and parses normally once memory is back */
  CHECK(asmdiag_parse_file(path, out, 4) == 1);
  unlink(path);

  /* The project index, failing each of its allocations in turn: it says it
     is incomplete, and whatever it kept still holds together. */
  char dir[] = "/tmp/nstudio_projoomXXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  put_file(dir, "m.asm", "main\n    INCLUDE a.inc\n    INCLUDE b.inc\nend\n");
  put_file(dir, "a.inc", "alpha\nbeta\n    INCLUDE b.inc\n");
  put_file(dir, "b.inc", "gamma\n");
  char root[96];
  snprintf(root, sizeof(root), "%s/m.asm", dir);
  Project p;
  project_init(&p, &asmlang_project);
  int k, bad = 0;
  for (k = 0; k < 200; k++) {
    fail_alloc_after(k);
    int whole = project_open(&p, root);
    fail_alloc_never();
    if (whole != !p.incomplete || !project_consistent(&p))
      bad++;
    if (whole)
      break;
  }
  CHECK(bad == 0);
  CHECK(k > 0 && k < 200); /* some did fail, and it got through in the end */
  CHECK(p.nfiles == 3 && p.nsyms == 5);
  project_close(&p);
  const char *made[] = {"m.asm", "a.inc", "b.inc"};
  for (int i = 0; i < 3; i++) {
    snprintf(root, sizeof(root), "%s/%s", dir, made[i]);
    unlink(root);
  }
  rmdir(dir);
}

/* ================================================================ */
/* gb_load_file  (opening a file into the editor's buffer)          */
/* ================================================================ */

/* Write `n` bytes to a fresh temp file; returns 1 and fills path_out. */
static int write_tmp_bytes(const char *bytes, int n, char *path_out) {
  strcpy(path_out, "/tmp/nstudio_loadXXXXXX");
  int fd = mkstemp(path_out);
  if (fd < 0)
    return 0;
  int ok = write(fd, bytes, (size_t)n) == n;
  close(fd);
  return ok;
}

/* Does the buffer hold exactly these bytes? */
static int gb_equals(const GapBuf *g, const char *bytes, int n) {
  if (gb_len(g) != n)
    return 0;
  for (int i = 0; i < n; i++)
    if (gb_get(g, i) != bytes[i])
      return 0;
  return 1;
}

static void test_gb_load(void) {
  printf("gb_load_file\n");
  char path[64];
  GapBuf g;
  int crlf;

  /* a source: CRLF becomes LF, and the style is reported */
  CHECK(write_tmp_bytes("a\r\nb\r\n", 6, path));
  CHECK(gb_load_file(&g, path, GB_TEXT, &crlf, NULL) == GB_LOAD_OK);
  CHECK(gb_equals(&g, "a\nb\n", 4));
  CHECK(crlf == 1);
  CHECK(g.gap_lo == 0); /* cursor at the top */
  gb_free(&g);
  unlink(path);

  /* anything else is byte-exact, NUL and CRLF included */
  CHECK(write_tmp_bytes("x\0y\r\n", 5, path));
  CHECK(gb_load_file(&g, path, GB_BYTES, &crlf, NULL) == GB_LOAD_OK);
  CHECK(gb_equals(&g, "x\0y\r\n", 5));
  CHECK(crlf == 0);
  gb_free(&g);

  /* left to guess, a file holding a NUL is binary: byte-exact, and said so */
  int binary = -1;
  CHECK(gb_load_file(&g, path, GB_GUESS, &crlf, &binary) == GB_LOAD_OK);
  CHECK(gb_equals(&g, "x\0y\r\n", 5));
  CHECK(crlf == 0 && binary == 1);
  gb_free(&g);
  unlink(path);

  /* ...even when the NUL is its very last byte */
  CHECK(write_tmp_bytes("text\r\n\0", 7, path));
  CHECK(gb_load_file(&g, path, GB_GUESS, &crlf, &binary) == GB_LOAD_OK);
  CHECK(gb_equals(&g, "text\r\n\0", 7));
  CHECK(crlf == 0 && binary == 1);
  gb_free(&g);
  unlink(path);

  /* ...and one without is text, whatever it is called */
  CHECK(write_tmp_bytes("a\r\nb\tc\xe9\r\n", 9, path));
  binary = -1;
  CHECK(gb_load_file(&g, path, GB_GUESS, &crlf, &binary) == GB_LOAD_OK);
  CHECK(gb_equals(&g, "a\nb\tc\xe9\n", 7));
  CHECK(crlf == 1 && binary == 0);
  gb_free(&g);
  unlink(path);

  /* an empty file is text */
  CHECK(write_tmp_bytes("", 0, path));
  binary = -1;
  CHECK(gb_load_file(&g, path, GB_GUESS, &crlf, &binary) == GB_LOAD_OK);
  CHECK(gb_len(&g) == 0 && crlf == 0 && binary == 0);
  gb_free(&g);
  unlink(path);

  /* no such file: an empty buffer, to become it */
  CHECK(gb_load_file(&g, "/tmp/nstudio_no_such_file_zzz", GB_TEXT, &crlf,
                     NULL) == GB_LOAD_MISSING);
  CHECK(gb_len(&g) == 0);
  gb_free(&g);

  /* whichever allocation fails, an existing file is loaded whole or reported
     as failed - never as missing, never in part - since an empty buffer that
     looked like the file would be saved over it */
  static char big[10000];
  for (int i = 0; i < (int)sizeof(big); i++)
    big[i] = (char)('a' + i % 26);
  CHECK(write_tmp_bytes(big, (int)sizeof(big), path));
  int saw_failed = 0, saw_ok = 0, bad = 0;
  for (int k = 0; k < 4; k++) {
    fail_alloc_after(k);
    GbLoadResult r = gb_load_file(&g, path, GB_TEXT, &crlf, NULL);
    fail_alloc_never();
    if (r == GB_LOAD_FAILED) {
      saw_failed = 1;
      if (gb_len(&g) != 0)
        bad++;
    } else if (r == GB_LOAD_OK) {
      saw_ok = 1;
      if (!gb_equals(&g, big, (int)sizeof(big)))
        bad++;
    } else {
      bad++;
    }
    gb_free(&g);
  }
  CHECK(bad == 0);
  CHECK(saw_failed && saw_ok);
  unlink(path);
}

/* ================================================================ */
/* nasmlink  (how nStudio calls nasm; integration/ checks it against */
/*            nasm itself)                                           */
/* ================================================================ */
static void test_nasmlink(void) {
  printf("nasmlink\n");
  char out[64];

  /* the output name: every extension replaced by .tns, as make_outpath does */
  CHECK(nasmlink_output_path("/documents/foo/bar.asm.tns", out, sizeof(out)));
  CHECK(strcmp(out, "/documents/foo/bar.tns") == 0);
  CHECK(nasmlink_output_path("/d/a.b.c", out, sizeof(out)));
  CHECK(strcmp(out, "/d/a.tns") == 0);
  CHECK(nasmlink_output_path("/d/noext", out, sizeof(out)));
  CHECK(strcmp(out, "/d/noext.tns") == 0);
  CHECK(nasmlink_output_path("/d.dir/x.asm", out, sizeof(out)));
  CHECK(strcmp(out, "/d.dir/x.tns") == 0); /* only the name loses its dots */
  CHECK(nasmlink_output_path("/d/x.tns", out, sizeof(out)) == 0); /* itself */
  CHECK(nasmlink_output_path("", out, sizeof(out)) == 0);
  CHECK(nasmlink_output_path("/d/long-name.asm", out, 12) == 0); /* no room */

  /* the command line: source, user tokens, then nStudio's own options */
  static NasmInvocation inv;
  CHECK(nasmlink_invocation(&inv, "/d/p.asm.tns", "  --a   --b\t--c ",
                            "/x/d.json", "zehn", (const void *)0x1234));
  CHECK(inv.argc == 10);
  CHECK(strcmp(inv.argv[0], "/d/p.asm.tns") == 0);
  CHECK(strcmp(inv.argv[1], "--a") == 0 && strcmp(inv.argv[3], "--c") == 0);
  CHECK(strcmp(inv.argv[4], "--no-ui") == 0);
  CHECK(strcmp(inv.argv[5], "--report=2") == 0);
  CHECK(strcmp(inv.argv[6], "--format=zehn") == 0);
  CHECK(strcmp(inv.argv[7], "--diagnostics-file=/x/d.json") == 0);
  CHECK(strcmp(inv.argv[8], "--fb") == 0);
  CHECK(strcmp(inv.argv[9], "4660") == 0); /* 0x1234, in decimal */
  /* no format: nasm chooses */
  CHECK(nasmlink_invocation(&inv, "/d/p.asm", NULL, "/x/d.json", NULL, NULL));
  CHECK(inv.argc == 6);
  CHECK(strcmp(inv.argv[3], "--diagnostics-file=/x/d.json") == 0);
  CHECK(strcmp(inv.argv[5], "0") == 0);
  /* at most 16 user tokens, so the injected options always fit */
  CHECK(nasmlink_invocation(&inv, "/d/p.asm",
                            "a b c d e f g h i j k l m n o p q r s t",
                            "/x/d.json", "prg", NULL));
  CHECK(inv.argc == NASMLINK_MAX_ARGS);
  CHECK(strcmp(inv.argv[16], "p") == 0);
  CHECK(strcmp(inv.argv[17], "--no-ui") == 0);
  CHECK(strcmp(inv.argv[19], "--format=prg") == 0);
  CHECK(strncmp(inv.argv[20], "--diagnostics-file=", 19) == 0);
  /* only the formats nasm knows */
  CHECK(nasmlink_invocation(&inv, "/d/p.asm", "", "/x/d.json", "elf", NULL) ==
        0);
  /* a path that cannot be passed whole is not passed at all */
  static char longpath[700];
  memset(longpath, 'x', sizeof(longpath) - 1);
  longpath[0] = '/';
  CHECK(nasmlink_invocation(&inv, longpath, "", "/x/d.json", "zehn", NULL) ==
        0);
  CHECK(nasmlink_invocation(&inv, "/d/p.asm", "", longpath, "zehn", NULL) ==
        0);

  /* an INCLUDE operand, read as nasm reads the line */
  CHECK(nasmlink_include_operand("    INCLUDE inc/a.inc", out, sizeof(out)));
  CHECK(strcmp(out, "inc/a.inc") == 0);
  CHECK(nasmlink_include_operand("    include x.inc ; why", out, sizeof(out)));
  CHECK(strcmp(out, "x.inc") == 0);
  CHECK(nasmlink_include_operand("\tGET\tz.inc\t", out, sizeof(out)));
  CHECK(strcmp(out, "z.inc") == 0);
  /* a label may come first; a directive in column 0 IS the label */
  CHECK(nasmlink_include_operand("here INCLUDE y.inc", out, sizeof(out)));
  CHECK(strcmp(out, "y.inc") == 0);
  CHECK(nasmlink_include_operand("INCLUDE y.inc", out, sizeof(out)) == 0);
  /* the operand runs to the comment, inner blanks and quoted ';' included */
  CHECK(nasmlink_include_operand("    INCLUDE a\tb.inc", out, sizeof(out)));
  CHECK(strcmp(out, "a\tb.inc") == 0);
  CHECK(nasmlink_include_operand("    INCLUDE \"x;y\".inc ; c", out,
                                 sizeof(out)));
  CHECK(strcmp(out, "\"x;y\".inc") == 0);
  CHECK(nasmlink_include_operand("    INCLUDE", out, sizeof(out)) == 0);
  CHECK(nasmlink_include_operand("    mov r0, r1", out, sizeof(out)) == 0);
  CHECK(nasmlink_include_operand("; INCLUDE x.inc", out, sizeof(out)) == 0);

  /* resolution against the includer, as nasm's abspath() does */
  const char *main_file = "/documents/p/main.asm.tns";
  char path[128];
  CHECK(nasmlink_resolve_include(main_file, "inc/a.inc", path, sizeof(path)));
  CHECK(strcmp(path, "/documents/p/inc/a.inc") == 0);
  CHECK(nasmlink_resolve_include(main_file, "./a.inc", path, sizeof(path)));
  CHECK(strcmp(path, "/documents/p/a.inc") == 0);
  CHECK(nasmlink_resolve_include(main_file, "../lib/b.inc", path, sizeof(path)));
  CHECK(strcmp(path, "/documents/lib/b.inc") == 0);
  CHECK(nasmlink_resolve_include(main_file, "../../x.inc", path, sizeof(path)));
  CHECK(strcmp(path, "/x.inc") == 0);
  CHECK(nasmlink_resolve_include(main_file, "/abs/y.inc", path, sizeof(path)));
  CHECK(strcmp(path, "/abs/y.inc") == 0);
  /* only leading ./ and ../ are resolved; the rest is kept as written */
  CHECK(nasmlink_resolve_include(main_file, "sub/../c.inc", path, sizeof(path)));
  CHECK(strcmp(path, "/documents/p/sub/../c.inc") == 0);
  CHECK(nasmlink_resolve_include(main_file, "inc/a.inc", path, 12) == 0);
}

int main(void) {
  test_util();
  test_scroll_bounce();
  test_optab();
  test_gapbuf();
  test_gb_load();
  test_nasmlink();
  test_lines_shift();
  test_textdiff();
  test_textdiff_gap();
  test_undo();
  test_asmdiag();
  test_asmreport();
  test_relative_path();
  test_asmlang();
  test_asmlang_lines();
  test_project();
  test_asmdb();
  test_fileio();
  test_alloc_failures();

  printf("\n%d checks, %d failed\n", g_checks, g_fails);
  return g_fails ? 1 : 0;
}
