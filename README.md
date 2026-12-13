# nStudio

<p align="center">
  <img src="screenshots/release1.0.gif" alt="nStudio">
</p>

## About

nStudio is an ARM assembly editor for the TI-Nspire CX and CX II calculators running Ndless. It lets you write, edit, and navigate ARM assembly source directly on the calculator.

## Features

* **Gap-buffer text editor**: Insert and delete without rewriting the whole buffer on each keystroke.
* **Syntax highlighting**: ARM mnemonics, registers, immediates, labels, comments, directives, and string literals. Classification uses the same keyword tables as the companion `nasm` assembler, so what highlights is what assembles (both pre-UAL `LDMEQFD` and UAL `LDMFDEQ`/`SUBSEQ` suffix orders are recognised). Following nasm/nAssembler syntax, a **label is any identifier in column 0 with no trailing colon**, and instructions must be indented.
* **Editing**: Undo/redo (coalesced by word), cut/copy/paste, select all, block indent/outdent, and search / replace (with case toggle and Replace All).
* **Line Endings**: Detects and preserves **LF** or **CRLF**; the current mode is shown in the status bar and can be toggled from the File menu.
* **Programs, not just files**: The file you open is a program: nStudio reads it and every file it `INCLUDE`s, directly or not, and indexes their labels. Moving into one of those files keeps the program, so Ctrl+B still builds the file you opened, and labels and errors are found in all of them. Opening any other file starts a new program, and files beside it that it does not include are never read. Opening an included file directly makes it a program of its own.
* **Plain text for everything else**: A file whose name does not match your ASM source extension is edited as plain text: no syntax colours, and no Assemble, label or reference commands, which leave the menu. With the extension left empty in Preferences, every file is a source. Files a program includes are read as sources, whatever they are called.
* **Read-only Guard**: A file holding binary data opens read-only (shown as `[RO]`), whatever it is called; the first edit asks before enabling editing, so binaries are never accidentally corrupted. Text files always open editable.
* **Assemble & Run**: Invoke the `nasm` assembler on the program directly from the editor (Ctrl+B), if its path is configured in Settings: from any of its files, it builds the file you opened, which the Assemble menu names when you are in another one. nasm works behind the editor without dialogs of its own, building in the **Build Format** set in Preferences: Zehn (the default), PRG, or Ask each time. Prefer Zehn: a CX II runs a PRG program in Ndless's compatibility mode. Building without nasm's dialogs needs nasm 1.3 or later; nasm 1.2 still shows its own, and jumping to errors needs nasm 1.2 or later. An older nasm still assembles, but nStudio cannot see its errors. A successful build says which program it made, in which format and how big, and offers to run it straight away; **Ctrl+R** re-runs it later without reassembling (warning first if the source has changed since). When assembly fails, nStudio first lists every error as a summary (turn **List Errors** off in Preferences to skip it), then jumps the cursor to the first error in the current file, showing the message in the status bar; one too long for the screen scrolls there, to its end and back, pausing at each side, until the next keypress. An error in an `INCLUDE`d file is first shown at the `INCLUDE` that brought it in, naming its file; **Ctrl + N / Ctrl + P** then step through every error of the program, opening each one's file, and **Ctrl + E** lists them all again. Editing a file drops only that file's errors. **Ctrl + D** shows the full diagnostic with its include chain and related locations ("previously defined here"), which can be jumped to in any of the program's files.
* **File browser**: Navigate the Ndless filesystem to open existing files and save your work. `INCLUDE` directives can be followed straight to the included file, resolved the same way the assembler resolves them.
* **Instruction & syscall catalogs**: Offline reference for ARM instructions (signatures, descriptions, CPSR flag effects) and the full Ndless syscall list; insert or view details in place.
* **Navigation**: Jump to a specific line, browse every label of the program, go to a label's definition from any reference to it, or list every reference to it - in whichever of the program's files they are. Every jump is remembered, so **Ctrl + Shift + Enter** retraces your steps, across files too.
* **Themes**: Dark and Light presets, or a custom color scheme, including the three colors that bracket pairs cycle through by nesting depth. Settings are shared with the `nasm` assembler.
* **Character map**: Insert special symbols that are not on the physical keypad.

## Controls & Shortcuts

### Editor: movement

* **Arrows**: Move cursor
* **Ctrl + Left/Right**: Jump by word
* **Ctrl + Up/Down**: Page up / Page down
* **Home / Doc**: Start / end of line
* **Ctrl + Home**: Top of file
* **Ctrl + Menu**: Bottom of file
* **Shift + move**: Extend selection (works with all of the above)

### Editor: editing

* **Ctrl + Z / Ctrl + Y**: Undo / Redo
* **Ctrl + X / Ctrl + C / Ctrl + V**: Cut / Copy / Paste
* **Ctrl + A**: Select All
* **Tab / Shift + Tab**: Indent / outdent (a selection indents the whole block; otherwise aligns to the next tab stop)
* **Ctrl + Del / Ctrl + Shift + Del**: Delete previous / next word

### Editor: files & tools

* **Ctrl + S / Ctrl + Shift + S**: Save / Save As
* **Ctrl + O**: Open File
* **Ctrl + F / Ctrl + H**: Search / Replace
* **Ctrl + G**: Go to Line
* **Ctrl + L**: Label Browser — every label of the program, this file's first
* **Ctrl + U**: List every reference to the label under the cursor, in all of the program's files; Enter jumps to one
* **Ctrl + Enter**: Go to what the line refers to — the target of a `B`/`BL`/`BX` branch, the identifier under the cursor (defined in any file of the program), or the file named by an `INCLUDE` (at the current error, when that error came through it)
* **Ctrl + Shift + Enter**: Jump back to where you were before the last jump — including reopening the previous file if the jump followed an `INCLUDE`
* **Ctrl + B**: Assemble the program with `nasm` (offers to run the result on success)
* **Ctrl + R**: Run the program already built, without reassembling
* **Ctrl + N / Ctrl + P**: Jump to the next / previous assemble error, opening its file if need be (wraps around; editing a file drops its errors)
* **Ctrl + E**: Diagnostics panel — every error from the last assemble; Enter goes to one, in any of the program's files
* **Ctrl + D**: Diagnostic details for the current error — full message, the `INCLUDE` chain it came through, and related locations (Enter jumps to one)
* **Ctrl + Trig**: Instruction help for the mnemonic under the cursor
* **Menu**: Open the menu bar
* **Catalog (Book Key)**: ARM instruction catalog
* **Shift + Catalog**: Ndless syscall catalog
* **Ctrl + Catalog**: Special character map
* **Esc**: Quit (prompts if there are unsaved changes)

### Search / Replace

* **Enter**: Next match (Search) / replace this match (Replace)
* **Tab**: Toggle case sensitivity (Search) / skip this match (Replace)
* **A**: Replace all remaining matches (Replace)
* **Esc**: Finish

### File Browser

* **Arrows**: Navigate files and folders
* **Enter**: Enter folder / Open file
* **Tab**: Toggle file filter (all files vs `.<ext>.tns`), or confirm the destination folder in "Save As"
* **Esc**: Cancel / Close

The directory path shown with a leading double slash (e.g. `//documents`) marks a filesystem root folder; this is the calculator's own convention.

### Catalog / Cheatsheet

* **Arrows**: Navigate categories and instructions
* **Enter**: Insert the selected mnemonic into the editor
* **Shift + Enter**: Show detailed information about the selected instruction

## Building from Source

To build nStudio from source, you will need the [Ndless SDK](https://github.com/ndless-nspire/Ndless) installed and properly configured on your system.

1. Clone the repository.
2. Ensure the Ndless toolchain binaries (`nspire-gcc`, `nspire-ld`, `genzehn`, `make-prg`) are in your PATH.
3. Run the following command in the project directory:

```bash
make
```

This will produce the `nstudio.tns` executable.

## Testing

Both test suites run on the computer, with its own C compiler rather than the Ndless toolchain:

```bash
make test         # unit tests of the core modules, then the editor itself
make integration  # nStudio and nasm together, end to end
```

The editor tests run the real editor, with its dialogs and drawing code, from key scripts: each scenario in `tests/editor/scenarios/` presses keys, then checks what the screen showed and what was saved. A stand-in build tool answers Ctrl+B with a prepared report, so the build flow is tested without nasm. `tests/editor/run.sh` explains how to write one.

The integration test builds nasm from its sources and assembles a set of scenarios exactly as the editor does, checking what nStudio makes of each result (diagnostics, where they point, the program it offers to run). It also checks that the settings file survives a round trip through nasm. It needs a checkout of [nasm](https://github.com/Ti64CLi/nasm): by default it looks in `./nasm`, or set `NASM_DIR=<path>`. `python3`, if present, is used to check nasm's diagnostics files against their documented format.

## Installation

1. Transfer the `nstudio.tns` file to your TI-Nspire using the TI-Nspire Student Software, N-Link, or TiLP.
2. Ensure Ndless is installed and active on your calculator.
3. Open `nstudio.tns` from the calculator's native file browser to launch the application. Settings are automatically saved to `/documents/ndless/nstudio.cfg`.

## License

This project is licensed under the GNU General Public License v3.0 (GPLv3).
