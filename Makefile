DEBUG = FALSE

GCC = nspire-gcc
LD  = nspire-ld
GENZEHN = genzehn

GCCFLAGS = -Wall -W -marm -MMD -MP
LDFLAGS =
ZEHNFLAGS = --name "nstudio" --uses-lcd-blit true --240x320-support true

ifeq ($(DEBUG),FALSE)
	GCCFLAGS += -Os
else
	GCCFLAGS += -O0 -g
endif

SRCS = nstudio.c gfx.c gfx_widget.c editor.c editor_view.c editor_edit.c editor_search.c editor_files.c editor_build.c editor_menu.c editor_ui.c asmui.c settings.c gapbuf.c syntax.c asmdb.c browser.c optab.c util.c buildreport.c fileio.c textdiff.c undo.c nasmlink.c asmlang.c project.c lang.c lang_arm.c
OBJS = $(SRCS:.c=.o)
DEPS = $(OBJS:.o=.d)
EXE = nstudio

all: $(EXE).tns

%.o: %.c
	$(GCC) $(GCCFLAGS) -c $< -o $@

$(EXE).elf: $(OBJS)
	$(LD) $^ -o $@ $(LDFLAGS)

$(EXE).tns: $(EXE).elf
	$(GENZEHN) --input $^ --output $@.zehn $(ZEHNFLAGS)
	make-prg $@.zehn $@
	rm $@.zehn

-include $(DEPS)

# ----------------------------------------------------------------------
# Host-side tests.  These run on the development machine with the system
# compiler (NOT nspire-gcc): unit tests of the pure modules, then the editor
# played from key scripts.  Each is compiled in a single invocation to a
# standalone binary, so no host .o files ever collide with the ARM objects
# above.
# ----------------------------------------------------------------------
HOSTCC ?= cc
HOSTCFLAGS = -Wall -W -O0 -g -I.
TEST_BIN = tests/run_tests
TEST_MODULES = util.c optab.c gapbuf.c buildreport.c asmdb.c fileio.c textdiff.c undo.c nasmlink.c asmlang.c project.c

# The editor itself, with its dialogs and drawing code, built for the host
# and played from key scripts (tests/editor/).  tests/host/ stands in for
# Ndless's headers; GFX_HOST_TEXT lets the harness read the screen as text,
# and the config and report files are kept in each scenario's scratch folder.
EDITOR_HOST = tests/build/editor_host
EDITOR_HOST_SRCS = tests/editor_host.c editor.c editor_view.c editor_edit.c \
  editor_search.c editor_files.c editor_build.c editor_menu.c editor_ui.c \
  asmui.c gfx.c gfx_widget.c browser.c settings.c syntax.c lang.c lang_arm.c $(TEST_MODULES)

$(EDITOR_HOST): $(EDITOR_HOST_SRCS) $(wildcard *.h) $(wildcard tests/host/*.h)
	mkdir -p tests/build
	$(HOSTCC) $(HOSTCFLAGS) -Wno-format-truncation -Itests/host \
	  -DGFX_HOST_TEXT '-DSETTINGS_FILE="nstudio.cfg"' \
	  '-DLANG_REPORT_FILE="nstudio_diag.json"' -o $@ $(EDITOR_HOST_SRCS)

test: $(TEST_BIN) $(EDITOR_HOST)
	./$(TEST_BIN)
	sh tests/editor/run.sh $(EDITOR_HOST)

# --wrap lets the tests make a chosen allocation fail, so the out-of-memory
# paths - which decide whether an edit is recorded, whether the line table is
# complete, and whether undo stays consistent - are exercised rather than only
# reasoned about.  GNU ld only; the ARM build is unaffected.
TEST_LDFLAGS = -Wl,--wrap=malloc -Wl,--wrap=realloc

$(TEST_BIN): tests/run_tests.c $(TEST_MODULES)
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $^ $(TEST_LDFLAGS)

# ----------------------------------------------------------------------
# Integration test: nStudio's side of the exchange with nasm (nasmlink.c,
# buildreport.c and the settings code) against nasm's real command line, built
# for the host from its sources.  nasm is a separate repository: NASM_DIR
# points at a checkout of it.
# ----------------------------------------------------------------------
NASM_DIR ?= nasm

integration:
	sh integration/run.sh $(NASM_DIR)

clean:
	rm -f $(OBJS) $(DEPS) $(EXE).tns $(EXE).elf $(EXE).tns.zehn $(TEST_BIN)
	rm -rf integration/build tests/build

.PHONY: all clean test integration
