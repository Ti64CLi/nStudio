/*
 * editor_host.c
 * The editor, run on the build machine from a key script (tests/editor/).
 *
 * The real editor, dialogs and drawing code are compiled for the host against
 * the stand-ins in tests/host/: a script decides which keys are down, time
 * passes only in msleep(), the screen is read back as the text drawn on it
 * (gfx.c's GFX_HOST_TEXT seam), and nl_exec() runs a host program.
 *
 *   editor_host <script> [file]
 *
 * opens `file` (or an empty buffer) in the editor and plays the script.  What
 * the screen shows is printed at each `snap` and once more at the end, after
 * the editor returns - or after the script runs out with the editor still
 * open, which is not an error: a scenario that ends on a snap need not close
 * it.  The checks are tests/editor/run.sh's.
 *
 * Script: tokens separated by blanks; '#' starts a comment.
 *   "text"        type it, character by character ("\"" and "\\" escape)
 *   enter, esc, up, down, left, right, tab, del, home, doc, menu, cat,
 *   trig, space, a-z, 0-9 ...
 *                 press a key; joined with '+' to press several at once:
 *                 ctrl+s, shift+tab, ctrl+shift+s
 *   N*key         press it N times (5*down)
 *   wait N        let N ticks pass with no key down
 *   snap          print the screen as it is now
 *
 * Each press holds its keys for one tick and releases them for one, so every
 * press is seen once and never repeats.
 */

#include <ctype.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <keys.h>
#include <libndls.h>

#include "editor.h"
#include "gfx.h"
#include "lang.h"
#include "settings.h"

/* ---------------------------------------------------------------- */
/* The screen, as text                                              */
/* ---------------------------------------------------------------- */

/* The character drawn with its top-left corner at each pixel, 0 for none:
   `drawn` as drawing goes, `shown` as of the last gfx_flip(). */
static char drawn[GFX_H][GFX_W];
static char shown[GFX_H][GFX_W];

/* Forget the characters a rectangle covers any part of. */
static void forget(int x, int y, int w, int h) {
  int x0 = x - GFX_CHAR_W + 1, y0 = y - GFX_FONT_H + 1;
  for (int r = y0 < 0 ? 0 : y0; r < y + h && r < GFX_H; r++)
    for (int c = x0 < 0 ? 0 : x0; c < x + w && c < GFX_W; c++)
      drawn[r][c] = 0;
}

void gfx_host_text(int x, int y, char ch) {
  forget(x, y, GFX_CHAR_W, GFX_FONT_H);
  if (x >= 0 && x < GFX_W && y >= 0 && y < GFX_H)
    drawn[y][x] = ch;
}

void gfx_host_clear(int x, int y, int w, int h) { forget(x, y, w, h); }

int lcd_init(scr_type_t type) {
  (void)type;
  return 1;
}

void lcd_blit(void *buffer, scr_type_t type) {
  (void)buffer;
  (void)type;
  memcpy(shown, drawn, sizeof(shown));
}

/* Each pixel row holding text, as one line; a gap of a character or more
   between two characters reads as that many spaces. */
static void print_screen(const char *title) {
  printf("--- %s ---\n", title);
  for (int y = 0; y < GFX_H; y++) {
    char line[GFX_W + 1];
    int n = 0, next = -1;
    for (int x = 0; x < GFX_W; x++) {
      if (!shown[y][x])
        continue;
      if (next >= 0)
        for (int gap = (x - next) / GFX_CHAR_W; gap > 0 && n < GFX_W; gap--)
          line[n++] = ' ';
      if (n < GFX_W)
        line[n++] = shown[y][x];
      next = x + GFX_CHAR_W;
    }
    if (n == 0)
      continue;
    while (n > 0 && line[n - 1] == ' ')
      n--;
    line[n] = '\0';
    printf("%s\n", line);
  }
  fflush(stdout);
}

/* ---------------------------------------------------------------- */
/* The script                                                       */
/* ---------------------------------------------------------------- */

typedef enum { STEP_PRESS, STEP_WAIT, STEP_SNAP } StepKind;

#define CHORD_MAX 4

typedef struct {
  StepKind kind;
  t_key keys[CHORD_MAX]; /* STEP_PRESS: the keys held together */
  int nkeys;
  int ticks; /* STEP_WAIT */
  int line;  /* where it is in the script, for messages */
} Step;

static Step *steps;
static int nsteps, cap_steps;

static Step *new_step(StepKind kind, int line) {
  if (nsteps == cap_steps) {
    cap_steps = cap_steps ? cap_steps * 2 : 64;
    steps = realloc(steps, (size_t)cap_steps * sizeof(*steps));
    if (!steps) {
      fprintf(stderr, "out of memory\n");
      exit(2);
    }
  }
  Step *s = &steps[nsteps++];
  memset(s, 0, sizeof(*s));
  s->kind = kind;
  s->line = line;
  return s;
}

static const struct {
  const char *name;
  t_key key;
} key_names[] = {
    {"enter", KEY_NSPIRE_ENTER}, {"esc", KEY_NSPIRE_ESC},
    {"up", KEY_NSPIRE_UP},       {"down", KEY_NSPIRE_DOWN},
    {"left", KEY_NSPIRE_LEFT},   {"right", KEY_NSPIRE_RIGHT},
    {"tab", KEY_NSPIRE_TAB},     {"del", KEY_NSPIRE_DEL},
    {"home", KEY_NSPIRE_HOME},   {"doc", KEY_NSPIRE_DOC},
    {"menu", KEY_NSPIRE_MENU},   {"cat", KEY_NSPIRE_CAT},
    {"trig", KEY_NSPIRE_TRIG},   {"space", KEY_NSPIRE_SPACE},
    {"ctrl", KEY_NSPIRE_CTRL},   {"shift", KEY_NSPIRE_SHIFT},
    {"click", KEY_NSPIRE_CLICK},
};

/* The key whose unshifted character is `c` (a letter or a digit names its
   key), or HOST_KEY_NONE. */
static t_key key_of_char(char c) {
  for (int i = 0; i < gfx_char_keymap_size; i++)
    if (gfx_char_keymap[i].normal == c)
      return gfx_char_keymap[i].key;
  return HOST_KEY_NONE;
}

static t_key key_named(const char *name, int len) {
  for (unsigned i = 0; i < sizeof(key_names) / sizeof(key_names[0]); i++)
    if ((int)strlen(key_names[i].name) == len &&
        strncmp(key_names[i].name, name, (size_t)len) == 0)
      return key_names[i].key;
  if (len == 1)
    return key_of_char(name[0]);
  return HOST_KEY_NONE;
}

static void fail_script(int line, const char *what, const char *tok) {
  fprintf(stderr, "script line %d: %s: %s\n", line, what, tok);
  exit(2);
}

/* Steps to type `c`: its key, with Shift or Ctrl when the keymap gives it
   there, or Enter for a new line. */
static void type_char(char c, int line) {
  Step *s = new_step(STEP_PRESS, line);
  if (c == '\n') {
    s->keys[s->nkeys++] = KEY_NSPIRE_ENTER;
    return;
  }
  for (int i = 0; i < gfx_char_keymap_size; i++) {
    const GfxKeyMap *m = &gfx_char_keymap[i];
    if (m->normal == c) {
      s->keys[s->nkeys++] = m->key;
      return;
    }
  }
  for (int i = 0; i < gfx_char_keymap_size; i++) {
    const GfxKeyMap *m = &gfx_char_keymap[i];
    if (m->shifted == c) {
      s->keys[s->nkeys++] = KEY_NSPIRE_SHIFT;
      s->keys[s->nkeys++] = m->key;
      return;
    }
  }
  char tok[2] = {c, '\0'};
  fail_script(line, "no key types", tok);
}

static void parse_script(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) {
    perror(path);
    exit(2);
  }

  /* A tick with no key down first: the editor waits for every key to be up
     before it reads one, and would take a key held from the start for one
     held over from before it opened. */
  new_step(STEP_WAIT, 0)->ticks = 1;

  char buf[4096];
  int line = 0;
  while (fgets(buf, sizeof(buf), f)) {
    line++;
    char *p = buf;
    for (;;) {
      while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
      if (!*p || *p == '#')
        break;

      if (*p == '"') {
        for (p++; *p && *p != '"'; p++) {
          if (*p == '\\' && p[1])
            p++;
          type_char(*p, line);
        }
        if (*p != '"')
          fail_script(line, "unterminated text", buf);
        p++;
        continue;
      }

      char *start = p;
      while (*p && !isspace((unsigned char)*p))
        p++;
      char tok[128];
      snprintf(tok, sizeof(tok), "%.*s", (int)(p - start), start);

      if (strcmp(tok, "snap") == 0) {
        new_step(STEP_SNAP, line);
        continue;
      }
      if (strcmp(tok, "wait") == 0) {
        Step *s = new_step(STEP_WAIT, line);
        s->ticks = (int)strtol(p, &p, 10);
        continue;
      }

      int times = 1;
      char *chord = tok, *star = strchr(tok, '*');
      if (star) {
        times = atoi(tok);
        chord = star + 1;
      }
      Step one;
      memset(&one, 0, sizeof(one));
      one.kind = STEP_PRESS;
      one.line = line;
      for (char *k = chord; *k;) {
        char *plus = strchr(k, '+');
        int len = plus ? (int)(plus - k) : (int)strlen(k);
        t_key key = key_named(k, len);
        if (key == HOST_KEY_NONE || one.nkeys == CHORD_MAX)
          fail_script(line, "unknown key", tok);
        one.keys[one.nkeys++] = key;
        k += len + (plus ? 1 : 0);
      }
      for (int i = 0; i < times; i++)
        *new_step(STEP_PRESS, line) = one;
    }
  }
  fclose(f);
}

/* ---------------------------------------------------------------- */
/* Time and the keyboard                                            */
/* ---------------------------------------------------------------- */

/* Ticks with no key down once the script is played, for whatever the editor
   finishes on its own (a scrolling status line), before giving up on it. */
#define END_TICKS 200

static int cur;          /* the step being played */
static int phase;        /* within a press: 0 held, 1 released */
static int waited;       /* within a wait: ticks so far */
static int end_ticks;    /* after the last step */
static long total_ticks; /* in all, to catch an editor that never sleeps */
static jmp_buf script_over;

static const Step *held(void) {
  if (cur < nsteps && steps[cur].kind == STEP_PRESS && phase == 0)
    return &steps[cur];
  return NULL;
}

int host_key_down(t_key key) {
  const Step *s = held();
  if (!s)
    return 0;
  for (int i = 0; i < s->nkeys; i++)
    if (s->keys[i] == key)
      return 1;
  return 0;
}

BOOL any_key_pressed(void) { return held() != NULL; }

/* Play the steps that take no time: snaps. */
static void run_snaps(void) {
  while (cur < nsteps && steps[cur].kind == STEP_SNAP) {
    char title[48];
    snprintf(title, sizeof(title), "snap (script line %d)", steps[cur].line);
    print_screen(title);
    cur++;
  }
}

/* One tick of time. */
static void tick(void) {
  if (++total_ticks > 1000000) {
    fprintf(stderr, "the editor did not finish in a million ticks\n");
    exit(2);
  }
  run_snaps();

  if (cur < nsteps) {
    Step *s = &steps[cur];
    if (s->kind == STEP_PRESS) {
      if (phase == 0) {
        phase = 1;
        return;
      }
      phase = 0;
    } else if (s->kind == STEP_WAIT) {
      if (++waited < s->ticks)
        return;
      waited = 0;
    }
    cur++;
    run_snaps();
    return;
  }

  if (++end_ticks >= END_TICKS)
    longjmp(script_over, 1);
}

void msleep(unsigned ms) {
  (void)ms;
  tick();
}

void idle(void) {}

/* ---------------------------------------------------------------- */
/* Running programs                                                 */
/* ---------------------------------------------------------------- */

/* Run `prg` with `args` and return its exit status, as nl_exec does; 0xDEAD
   when it cannot be run at all (on the host, a program built for the
   calculator). */
int nl_exec(const char *prg, int argsn, char *args[]) {
  char **argv = calloc((size_t)argsn + 2, sizeof(char *));
  if (!argv)
    return 0xDEAD;
  argv[0] = (char *)prg;
  for (int i = 0; i < argsn; i++)
    argv[i + 1] = args[i];

  printf("[nl_exec] %s", prg);
  for (int i = 0; i < argsn; i++)
    printf(" %s", args[i]);
  printf("\n");
  fflush(stdout);

  int status = 0xDEAD;
  pid_t pid = fork();
  if (pid == 0) {
    execv(prg, argv);
    _exit(127);
  }
  int ws;
  if (pid > 0 && waitpid(pid, &ws, 0) == pid && WIFEXITED(ws) &&
      WEXITSTATUS(ws) != 127)
    status = WEXITSTATUS(ws);
  free(argv);
  return status;
}

/* ---------------------------------------------------------------- */

int main(int argc, char **argv) {
  if (argc < 2 || argc > 3) {
    fprintf(stderr, "usage: %s <script> [file]\n", argv[0]);
    return 2;
  }
  parse_script(argv[1]);

  lang_declare_settings();
  settings_load();
  gfx_init();

  if (setjmp(script_over) == 0) {
    int saved = editor_open(argc == 3 ? argv[2] : "");
    printf("[editor returned %d]\n", saved);
    /* the step being played may be the one that closed the editor */
    if (cur + 1 < nsteps)
      printf("[script line %d and after not played]\n", steps[cur + 1].line);
  } else {
    printf("[editor still open]\n");
  }

  print_screen("final screen");
  return 0;
}
