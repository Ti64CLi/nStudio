/*
 * lang.c
 * The languages nStudio knows, and plain text.  See lang.h.
 */

#include <string.h>

#include "lang.h"

/* ARM assembly (lang_arm.c). */
extern const Language lang_arm;

/* In the order they are asked whether a file is theirs.  The first is also
   the language of a buffer with no name yet. */
static const Language *const languages[] = {&lang_arm};

#define NLANGUAGES ((int)(sizeof(languages) / sizeof(languages[0])))

const Language lang_plain = {.name = "Plain text"};

/* A program in a language without includes or definitions: its one file,
   with nothing found in it. */
static int no_operand(const char *line, char *out, int outsz) {
  (void)line;
  (void)out;
  (void)outsz;
  return 0;
}

static int no_resolve(const char *includer, const char *operand, char *out,
                      int outsz) {
  (void)includer;
  (void)operand;
  (void)out;
  (void)outsz;
  return 0;
}

static int no_mention(const char *line, const char *name) {
  (void)line;
  (void)name;
  return 0;
}

static const ProjectLang no_project = {no_operand, no_resolve, no_operand,
                                       no_mention};

const Language *lang_for_path(const char *path) {
  for (int i = 0; i < NLANGUAGES; i++)
    if (languages[i]->claims && languages[i]->claims(path))
      return languages[i];
  return &lang_plain;
}

const Language *lang_default(void) { return languages[0]; }

int lang_count(void) { return NLANGUAGES + 1; }

const Language *lang_at(int i) {
  return i >= 0 && i < NLANGUAGES ? languages[i] : &lang_plain;
}

int lang_is_source(const char *path) {
  return lang_for_path(path) != &lang_plain;
}

int lang_is_word_char(const Language *lang, char c) {
  const char *extra = lang->word_chars ? lang->word_chars : "_";
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z') || (c != '\0' && strchr(extra, c));
}

void lang_declare_settings(void) {
  for (int i = 0; i < NLANGUAGES; i++)
    if (languages[i]->nsettings > 0)
      settings_declare(languages[i]->name, languages[i]->settings,
                       languages[i]->nsettings);
}

const ProjectLang *lang_project(const Language *lang) {
  return lang->project ? lang->project : &no_project;
}
