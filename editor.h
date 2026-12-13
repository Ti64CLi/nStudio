#ifndef EDITOR_H
#define EDITOR_H

/*
 * editor.h
 * Text editor for TI-Nspire CX / CX II (Ndless)
 *
 * Features:
 *   - Gap-buffer backed text storage (efficient insert/delete)
 *   - Colouring, labels, reference windows and building for the language of
 *     the file (lang.h): ARM assembly as the nasm assembler reads it, driven
 *     by its own keyword tables.  Any other file is edited as plain text
 *   - Line numbers gutter, horizontal + vertical scrolling
 *   - Undo/redo, clipboard, search / replace, block indent
 *   - LF / CRLF line-ending modes
 *   - Read-only view for binary files
 *
 * Call editor_open(path) to launch the editor on a file.
 * Returns 1 if the file was written during the session, 0 otherwise.
 *
 * gfx_init() must have been called before editor_open().
 * The editor does NOT call gfx_deinit() on exit.
 */

/*
 * Open the editor on an existing file, or on an empty buffer if path
 * does not yet exist.  Blocks until the user quits.
 * Returns 1 if the file was written, 0 otherwise.
 */
int editor_open(const char *path);

#endif /* EDITOR_H */
