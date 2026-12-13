/*
 * asmui.h
 * The ARM reference windows: the instruction catalog, the Ndless syscall list
 * and their detail popups.
 *
 * They belong to the ARM language (lang_arm.c), which is the only caller; the
 * editor reaches them through it (lang.h).  They are drawn in editor_ui.c,
 * beside the editor's own dialogs, with which they share their look.
 */
#ifndef ASMUI_H_INCLUDED
#define ASMUI_H_INCLUDED

#include "asmdb.h"

/* Categorised ARM instruction catalog: collapsible groups, with a detail view
   for the selected entry.  Returns the chosen mnemonic - a pointer into the
   static catalog tables, so it stays valid - or NULL when cancelled. */
const char *catalog_pick(void);

/* Scrollable list of Ndless syscalls with their numbers and signatures.
   Returns the chosen entry (static storage), or NULL when cancelled. */
const SyscallInfo *syscall_pick(void);

/* Detail popup for one syscall: name, number, arguments and description.
   Shared with the instruction help, which shows it for the SWI under the
   cursor. */
void syscall_show_desc(const SyscallInfo *si);

/* Full-width detail popup for one instruction: signature, description and the
   CPSR flags it affects.  Used by the instruction help for the mnemonic under
   the cursor; the catalog keeps its own narrower detail view. */
void mnem_show_desc(const MnemInfo *mi);

#endif /* ASMUI_H_INCLUDED */
