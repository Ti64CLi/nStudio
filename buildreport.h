/*
 * buildreport.h
 * The results report a build tool leaves for nStudio: reading it, and judging
 * from it and the tool's exit status how the build went.
 *
 * ------------------------------------------------------------------
 * Contract between nStudio and a build tool
 * ------------------------------------------------------------------
 * nStudio runs the tool through nl_exec(), whose child has no reliably
 * captured stdout on the calculator, so the two communicate through a file.
 *
 *   1. nStudio removes the report file, then runs the tool with the arguments
 *      the language gives (LangBuild.command in lang.h), which tell it where
 *      to write the report.
 *
 *   2. The tool writes the file once, at the end.  Version 2 is a results
 *      report: a JSON object saying how the run ended (built, errors, refused,
 *      cancelled), the program built, its format and size, the error and
 *      warning counts - every one, including any the tool drops past its own
 *      cap - and the diagnostics.  Version 1 is the diagnostics alone, as a
 *      bare JSON array: "[]" on success, one object per diagnostic on failure,
 *      and nothing at all for a run that stopped before building.  That is why
 *      nStudio removes the file up front: a stale file from a previous run is
 *      never mistaken for this one.
 *
 *   3. After nl_exec() returns, nStudio parses the file as either shape
 *      (report_parse).  Absent or unreadable is "no report".
 *
 *   4. nl_exec() also returns the tool's exit status (REPORT_EXIT_* below), or
 *      Ndless's own code when the tool could not be run at all.
 *      report_outcome() combines the two channels.  From a report, a build
 *      succeeded when it says "assembled" and the status is 0.  From a bare
 *      array, only when the status is 0 AND the array is empty.  A tool that
 *      has no exit statuses always returns 0, which still works.
 *
 * Results report, keys in any order:
 *   version       2
 *   status        "assembled" | "errors" | "refused" | "cancelled"
 *                 ("assembled" means built, whatever the language)
 *   output        the program written (or that a failed build would have
 *                 written), "" when there is none
 *   format        the format built (a LangFormat id), "" when none was chosen
 *   code_size     bytes of machine code, 0 unless built
 *   errors, warnings   every diagnostic of that severity, kept or not
 *   diagnostics   the array below
 * Unknown keys are skipped, so later versions can add fields.
 *
 * Diagnostics, as the tool writes them (reused verbatim, never
 * reinterpreted).  Each object has, in order:
 *   severity      "error" | "warning" | "note"
 *   code          stable short identifier, or ""
 *   file          originating file path
 *   line          1-based line number, or -1 when not line-specific
 *   col, end_col  1-based half-open column span, 0 when unknown
 *   message       human-readable text
 *   source_line   text of the offending line          (parsed-and-ignored)
 *   expanded_from construct the line came from, or "" (parsed-and-ignored)
 *   related       [ {file,line,col,end_col,message} ] (stored, capped)
 *   include_stack [ {file,line} ]                      (stored, capped)
 * Both arrays are always present, empty when there is nothing to report;
 * include frames run outermost includer first.
 * Strings are JSON-escaped.  This parser reads by key name (not position),
 * skips nested arrays/objects it does not consume, and tolerates keys it does
 * not know, so it stays compatible if a tool adds fields.
 *
 * ------------------------------------------------------------------
 * Extending this later (kept deliberately cheap)
 * ------------------------------------------------------------------
 * report_parse_file() returns the whole batch, and Diag keeps the span,
 * code, secondary locations and INCLUDE chain, so a diagnostics panel,
 * jump-to-related or quick-fixes only need to add UI - no change to the
 * protocol or this parser.
 */
#ifndef BUILDREPORT_H_INCLUDED
#define BUILDREPORT_H_INCLUDED

/*
 * Diagnostics retained from one build.
 *
 * A tool may report more than this (the ARM one caps its own batch at 512), so
 * a very broken file can produce more and the extras are dropped - see
 * report_parse_file.
 * The limit is a memory decision rather than a protocol one: the batch is a
 * static array, so every byte per entry costs this many times over, and no one
 * works through sixty-four errors before building again.
 */
#define DIAG_MAX 64

typedef enum { DIAG_ERROR, DIAG_WARNING, DIAG_NOTE } DiagSeverity;

/*
 * Bounded per-diagnostic capacities.  A tool may emit more entries than these;
 * the parser keeps the first N, sets the matching *_truncated flag and never
 * fails - the primary diagnostic is always preserved.  The caps are a
 * deliberate trade-off: the retained batch is a static array of DIAG_MAX
 * diagnostics, so every byte here costs 100x in RAM on the calculator.
 */
/* The ARM tool attaches at most one related location (the "previously
   defined here" of a redefined label), so two is already headroom; include
   nesting
   deeper than four is not plausible on this device.  These two arrays are the
   bulk of an entry, so their sizes dominate the static footprint. */
#define DIAG_MAX_RELATED 2
#define DIAG_MAX_INCLUDE 4

/*
 * A secondary source location explaining the diagnostic, each with its own
 * message (e.g. "previously defined here").
 */
typedef struct {
  int line;    /* 1-based, or -1 when unknown */
  int col;     /* 1-based start column, or 0 when unknown */
  int end_col; /* 1-based exclusive end column, or 0 when unknown */
  char file[256];
  char message[192];
} DiagRelated;

/*
 * One frame of the INCLUDE chain: a file that included the next one, and the
 * line of the INCLUDE directive within it.  The tool orders these outermost
 * includer first, immediate parent last; that order is preserved verbatim.
 */
typedef struct {
  int line; /* 1-based line of the INCLUDE directive in `file` */
  char file[256];
} DiagInclude;

typedef struct {
  DiagSeverity severity;
  int line;    /* 1-based, or -1 when not tied to a line */
  int col;     /* 1-based start column, or 0 when unknown */
  int end_col; /* 1-based exclusive end column, or 0 when unknown */
  char code[32];
  char file[256];
  char message[192];

  /* Secondary locations, in the order the tool emitted them. */
  DiagRelated related[DIAG_MAX_RELATED];
  int related_count;     /* how many are stored (0..DIAG_MAX_RELATED) */
  int related_truncated; /* the tool emitted more than we kept */

  /* INCLUDE chain, empty when the diagnostic is in the top-level file. */
  DiagInclude include_stack[DIAG_MAX_INCLUDE];
  int include_count;     /* how many are stored (0..DIAG_MAX_INCLUDE) */
  int include_truncated; /* the tool emitted a deeper chain than we kept */
} Diag;

/*
 * Parse the JSON diagnostics file at `path` into out[0..max).  Returns the
 * number of diagnostics stored (0..max), or -1 if the file is absent or
 * cannot be read.  A malformed document is parsed best-effort.
 *
 * A batch longer than `max` is truncated to the first `max` entries.  Since the
 * count returned is then exactly `max`, a caller that cares can tell it may
 * have lost some and say so rather than presenting the total as complete.
 */
int report_parse_file(const char *path, Diag *out, int max);

/* How the run ended, as a results report states it. */
typedef enum {
  RUN_UNKNOWN,  /* no report, or a status this nStudio does not know */
  RUN_BUILT,    /* the program on disk is this build */
  RUN_ERRORS,   /* not built; the diagnostics say why */
  RUN_REFUSED,  /* not built: the program would overwrite the source */
  RUN_CANCELLED /* not built: the user cancelled in the tool */
} RunStatus;

/* What the diagnostics file says beyond the diagnostics themselves. */
typedef struct {
  int version; /* 0: no file; 1: a bare array; 2+: a results report.
                  The fields below are filled only from a report. */
  RunStatus status;
  char output[512]; /* the program built, or "" */
  char format[8];   /* the format built (a LangFormat id), or "" */
  int code_size;    /* bytes of machine code */
  int errors;       /* every error the tool found, including any dropped */
  int warnings;     /* likewise for warnings */
} BuildReport;

/*
 * Parse the diagnostics file at `path`, in either shape: fill *rep, and the
 * diagnostics into out[0..max) exactly as report_parse_file() does, with the
 * same return value.  *rep is always set; an absent file leaves version 0.
 */
int report_parse(const char *path, BuildReport *rep, Diag *out, int max);

/*
 * Index of the first diagnostic that belongs to `path` (see
 * report_same_file) and carries a real line number (line >= 1), or -1 if
 * none - e.g. when every error is in an INCLUDEd file.  Used to jump only when
 * the location exists in the buffer the editor currently shows.
 */
int report_first_for_file(const Diag *diags, int n, const char *path);

/*
 * Whether diagnostic `d` belongs to the file `path` (see report_same_file)
 * and carries a real line number (line >= 1) - i.e. it has a location the
 * editor can jump to in the buffer it currently shows.  Shared by
 * report_first_for_file and by the editor's error-navigation list.
 */
int report_in_file(const Diag *d, const char *path);

/*
 * Whether a file path recorded in a diagnostic (or in one of its related
 * locations / include frames) refers to `path`.  Both are normalised first -
 * "//", "." and ".." segments resolved - and then compared whole: two files
 * that merely share a name in different directories are different files.
 * Exposed so callers can test a related location, which carries its own file,
 * with exactly the rule report_in_file applies to the primary.
 */
int report_same_file(const char *diag_file, const char *path);

/*
 * Lexically normalise `in` into `out`: repeated '/' collapse, "." segments go,
 * and ".." removes the segment before it (nothing, at the root).  Returns 0 if
 * the result does not fit in `outsz` bytes.
 */
int report_normalize_path(const char *in, char *out, int outsz);

/* Where a diagnostic can be shown in the open file - see report_locate. */
typedef enum {
  DIAG_NOWHERE,   /* no line, or in a file the open one does not include */
  DIAG_AT_LINE,   /* on its own line, in the open file */
  DIAG_AT_INCLUDE /* in an included file: at the INCLUDE that brought it in */
} DiagPlace;

/*
 * Where diagnostic `d` can be shown in the file `path`: its own line (and
 * column) when it is in that file; otherwise the line of the innermost INCLUDE
 * in that file through which its own file was reached, with *col 0.  *line and
 * *col are set unless the result is DIAG_NOWHERE.
 */
DiagPlace report_locate(const Diag *d, const char *path, int *line, int *col);

/* Base name (component after the last '/') of a path; "" for NULL.  Handy for
   showing a compact origin in a status line. */
const char *report_base_name(const char *path);

/*
 * How to name `path` to someone looking at the file `from`: relative to the
 * folder `from` is in - "inc.tns" beside it, "sub/inc.tns" below it,
 * "../lib/inc.tns" elsewhere - or `path` itself, normalised, when that is
 * shorter.  Unlike a base name, two different files never get the same name.
 * Falls back to the base name if the result does not fit in `outsz` bytes.
 */
void report_relative_path(const char *path, const char *from, char *out,
                          int outsz);

/*
 * What nl_exec() returns when the program never ran: Ndless's loader reports
 * 0xDEAD when it could not load it at all (missing, not a program, out of
 * memory), and 0xBEEF when it declined and has already told the user why.
 */
#define REPORT_NL_CANNOT_RUN 0xDEAD
#define REPORT_NL_DECLINED 0xBEEF

/* A build tool's exit status. */
#define REPORT_EXIT_BUILT 0     /* the output file holds this build */
#define REPORT_EXIT_ERRORS 1    /* not built; the diagnostics say why */
#define REPORT_EXIT_NOT_RUN 2   /* cancelled or refused before building */
#define REPORT_EXIT_NO_REPORT 3 /* the report file could not be written */

/* What one build came to, judged from both channels together. */
typedef enum {
  BUILD_OK,          /* built: the program on disk is this build */
  BUILD_ERRORS,      /* failed, with diagnostics to show */
  BUILD_FAILED,      /* failed, without any diagnostic to show */
  BUILD_NOT_RUN,     /* the tool built nothing: cancelled or refused */
  BUILD_NO_REPORT,   /* the tool could not write the report file */
  BUILD_NOT_STARTED, /* Ndless could not run the tool */
  BUILD_DECLINED,    /* Ndless declined to run the tool, and said why */
  BUILD_UNKNOWN,     /* status 0 but no report file: a tool with neither
                        channel, which cannot say how it went */
  BUILD_REFUSED      /* the tool would not build: the program would overwrite
                        the source.  Only a report says so; a version 1 tool
                        shows it itself and returns NOT_RUN */
} BuildOutcome;

/*
 * Combine nl_exec()'s return value with report_parse_file()'s result.  Only
 * status 0 with an empty batch is success.  A non-empty batch means errors
 * whatever the status, since a tool without exit statuses returns 0, and a
 * status this nStudio does not know is never taken for success.
 */
BuildOutcome report_build_outcome(int exit_status, int ndiag);

/*
 * The same judgement from report_parse()'s results.  A results report
 * is believed over the batch: "assembled" with status 0 is success even with
 * warnings in the batch.  Without one (version < 2), this is exactly
 * report_build_outcome().
 */
BuildOutcome report_outcome(int exit_status, const BuildReport *rep,
                            int ndiag);

#endif /* BUILDREPORT_H_INCLUDED */
