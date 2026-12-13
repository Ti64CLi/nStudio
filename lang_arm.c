/*
 * lang_arm.c
 * ARM assembly, as nasm reads it and builds it, for the editor (lang.h).
 *
 * This is where the pieces that know ARM and nasm are put together: the
 * reading of a line (asmlang.c, on nasm's own keyword tables), the reference
 * data and its windows (asmdb.c, asmui.h), the exchange with nasm
 * (nasmlink.c) and the user's choices for them in Preferences.  Nothing of
 * the editor is used here, and the editor uses none of those directly.
 */

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "asmdb.h"
#include "asmlang.h"
#include "asmui.h"
#include "gfx.h"
#include "lang.h"
#include "nasmlink.h"
#include "settings.h"

/* ----------------------------------------------------------------
 * Files
 * ---------------------------------------------------------------- */

static const char *arm_extension(void) {
  return settings_text(&nasm_settings[NASM_SET_EXTENSION]);
}

/* Is `base` named ".<ext>.tns" or bare ".<ext>", whatever the case? */
static int named_ext(const char *base, const char *ext) {
  int nlen = (int)strlen(base);
  char suf[64];
  snprintf(suf, sizeof(suf), ".%s.tns", ext);
  int sl = (int)strlen(suf);
  if (nlen >= sl && strcasecmp(base + nlen - sl, suf) == 0)
    return 1;
  snprintf(suf, sizeof(suf), ".%s", ext);
  sl = (int)strlen(suf);
  return nlen >= sl && strcasecmp(base + nlen - sl, suf) == 0;
}

/* A source is named after the extension of Preferences - the rule nasm
   applies to decide what it warns about - and an included file ".inc", which
   nasm takes under any name.  With no extension set, every file is a
   source. */
static int arm_claims(const char *path) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  const char *ext = arm_extension();
  return ext[0] == '\0' || named_ext(base, ext) || named_ext(base, "inc");
}

/* ----------------------------------------------------------------
 * Lines
 * ---------------------------------------------------------------- */

/* After a SWI: the name of the syscall it makes, when the catalog knows it. */
static int arm_hint(const char *line, int len, char *out, int outsz) {
  long num;
  if (!asmlang_swi_number(line, len, &num))
    return 0;

  const char *name = get_syscall_name(num);
  if (!name)
    return 0;

  snprintf(out, (size_t)outsz, "[%s]", name);
  return (int)strlen(out);
}

static int arm_jump_target(const char *line, char *out, int outsz,
                           const char *why[LANG_WHY_LINES]) {
  int which = 0;
  int found = asmlang_branch_target(line, out, outsz, &which);

  if (found == LANG_JUMP_WHY) {
    if (which == 0) {
      why[0] = "No operand found on this branch instruction.";
      why[1] = NULL;
    } else {
      why[0] = "This branch uses a register operand,";
      why[1] = "not a label, cannot jump to definition.";
    }
  }
  return found;
}

/* ----------------------------------------------------------------
 * Reference windows
 * ---------------------------------------------------------------- */

/* The syscall list inserts the instruction that makes the call. */
static const char *arm_syscall_pick(void) {
  static char text[32];
  const SyscallInfo *sc = syscall_pick();
  if (!sc)
    return NULL;

  /* Format Ndless extensions natively as hex for readability */
  if (sc->num >= 0x200000)
    snprintf(text, sizeof(text), "swi #0x%X", sc->num);
  else
    snprintf(text, sizeof(text), "swi #%d", sc->num);
  return text;
}

static const LangCatalog arm_catalogs[] = {
    {"ARM Catalog", catalog_pick},
    {"Ndless Syscalls", arm_syscall_pick},
};

/* Help on what the cursor is on: the syscall of a SWI/SVC line, else the
   instruction whose mnemonic is under the cursor. */
static void arm_help(const char *line, int len, int col) {
  /* Check for SWI/SVC instructions on the current line */
  long sys_num = -1;
  if (asmlang_swi_number(line, len, &sys_num)) {
    for (int s = 0; s < g_nsyscalls; s++) {
      if (db_syscalls[s].num == sys_num) {
        syscall_show_desc(&db_syscalls[s]);
        return;
      }
    }
    char msg[64];
    snprintf(msg, sizeof(msg), "Syscall %ld (0x%lX) not in catalog.", sys_num,
             sys_num);
    const char *body[] = {msg};
    gfx_window_alert("Unknown Syscall", body, 1, "OK");
    return;
  }

  /* Standard ARM instruction lookup based on cursor position */
  if (col > len)
    col = len;
  int ws = col;
  while (ws > 0 &&
         (isalnum((unsigned char)line[ws - 1]) || line[ws - 1] == '_'))
    ws--;
  int we = col;
  while (we < len && (isalnum((unsigned char)line[we]) || line[we] == '_'))
    we++;
  int wlen = we - ws;

  if (wlen == 0) {
    const char *body[] = {"No instruction found under the cursor.",
                          "Place cursor on a mnemonic and try again."};
    gfx_window_alert("Cheat Sheet", body, 2, "OK");
    return;
  }

  const MnemInfo *mi = cheatsheet_lookup(line + ws, wlen);
  if (!mi) {
    char msg[80];
    snprintf(msg, sizeof(msg), "'%.*s' is not a known ARM instruction.",
             wlen > 32 ? 32 : wlen, line + ws);
    const char *body[] = {msg};
    gfx_window_alert("Cheat Sheet", body, 1, "OK");
    return;
  }

  mnem_show_desc(mi);
}

/* ----------------------------------------------------------------
 * Building, with nasm
 * ---------------------------------------------------------------- */

static const char *arm_tool_path(void) {
  return settings_text(&nasm_settings[NASM_SET_PATH]);
}

static const LangFormat arm_formats[] = {{"zehn", "Zehn"}, {"prg", "PRG"}};

static const char *const arm_format_help[] = {
    "Zehn: runs natively on every model.", "PRG: legacy; a CX II runs it in",
    "compatibility mode."};

/* Build Format in Preferences: Zehn, PRG, or ask each time. */
static int arm_format(void) {
  int fmt = *settings_choice(&nasm_settings[NASM_SET_FORMAT]);
  return (fmt == 0 || fmt == 1) ? fmt : -1;
}

/* The command line nasm is given (see nasmlink.h), with the user's extra
   arguments from Preferences.  Static rather than on the caller's stack:
   nl_exec runs nasm on that very stack, below the caller's frame. */
static int arm_command(const char *src, const char *format, const char *report,
                       const void *fb, char ***argv) {
  static NasmInvocation inv;
  if (!nasmlink_invocation(&inv, src,
                           settings_text(&nasm_settings[NASM_SET_ARGS]), report,
                           format, fb))
    return 0;
  *argv = inv.argv;
  return inv.argc;
}

static const LangBuild arm_build = {
    .verb = "Assemble",
    .doing = "Assembling",
    .done = "Assembled",
    .noun = "Assembly",
    .tool = "nasm",
    .tool_path = arm_tool_path,
    .formats = arm_formats,
    .nformats = 2,
    .format = arm_format,
    .format_help = arm_format_help,
    .nformat_help = 3,
    .command = arm_command,
    .output_path = nasmlink_output_path,
    .no_report_note = " (error navigation needs 1.2+)",
};

/* ---------------------------------------------------------------- */

const Language lang_arm = {
    .name = "ARM assembly",
    .claims = arm_claims,
    .extension = arm_extension,
    .word_chars = "_",
    .settings = nasm_settings,
    .nsettings = NASM_NSETTINGS,
    .classify = asmlang_classify,
    .hint = arm_hint,
    .project = &asmlang_project,
    .jump_target = arm_jump_target,
    .catalogs = arm_catalogs,
    .ncatalogs = 2,
    .help_label = "Instruction Help",
    .help = arm_help,
    .build = &arm_build,
};
