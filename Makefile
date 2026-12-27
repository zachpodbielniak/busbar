# Makefile - busbar: what is plugged in, and is it running at full speed?
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# `make` builds the library and the binary, `make tests` builds and runs
# the hermetic suite, `make help` lists every target.

.DEFAULT_GOAL := all
include config.mk

# ── libbusbar (all logic) ──────────────────────────────────────────────
LIB_SOURCES := \
	src/core/busbar-error.c \
	src/core/busbar-version.c \
	src/util/busbar-io.c \
	src/util/busbar-output.c \
	src/model/busbar-speed.c \
	src/model/busbar-device.c \
	src/model/busbar-snapshot.c \
	src/probe/busbar-source.c \
	src/probe/busbar-parsers.c \
	src/probe/busbar-usb.c \
	src/probe/busbar-pci.c \
	src/probe/busbar-storage.c \
	src/probe/busbar-displays.c \
	src/probe/busbar-network.c \
	src/probe/busbar-system.c \
	src/probe/busbar-power.c \
	src/probe/busbar-bluetooth.c \
	src/probe/busbar-assemble.c \
	src/probe/busbar-probe.c \
	src/probe/busbar-monitor.c \
	src/history/busbar-event.c \
	src/history/busbar-history.c \
	src/config/busbar-config.c \
	src/fleet/busbar-fleet.c \
	src/action/busbar-action.c \
	src/action/busbar-eject.c \
	src/rules/busbar-issue.c \
	src/rules/busbar-query.c \
	src/theme/busbar-theme.c \
	src/document/busbar-document.c \
	src/document/busbar-layout.c \
	src/document/busbar-render.c \
	src/document/busbar-page.c \
	src/document/busbar-data.c \
	src/core/busbar-app.c \
	src/mcp/busbar-mcp.c

PUBLIC_HEADERS := \
	src/busbar.h \
	src/core/busbar-types.h \
	src/core/busbar-error.h \
	src/model/busbar-speed.h \
	src/model/busbar-device.h \
	src/model/busbar-snapshot.h \
	src/probe/busbar-probe.h \
	src/history/busbar-event.h \
	src/rules/busbar-issue.h \
	src/rules/busbar-query.h \
	src/theme/busbar-theme.h \
	src/document/busbar-document.h \
	src/document/busbar-layout.h \
	src/document/busbar-page.h \
	src/util/busbar-output.h \
	src/config/busbar-config.h \
	src/fleet/busbar-fleet.h \
	src/action/busbar-action.h \
	src/core/busbar-app.h \
	src/mcp/busbar-mcp.h

# ── the binary (presentation only) ─────────────────────────────────────
CLIENT_SOURCES := \
	clients/main.c \
	clients/busbar-client.c \
	clients/cli/busbar-cli.c
ifeq ($(GTK),1)
CLIENT_SOURCES += clients/gtk/busbar-gtk.c clients/gtk/busbar-gtk-page.c clients/gtk/busbar-gtk-dialogs.c
endif
ifeq ($(TUI),1)
CLIENT_SOURCES += clients/tui/busbar-tui.c clients/tui/busbar-tui-draw.c
endif

TESTS := test-core test-io test-rules test-probe test-app test-cli
ifeq ($(MCP),1)
TESTS += test-mcp
endif
ifeq ($(GTK),1)
TESTS += test-gtk
endif
ifeq ($(TUI),1)
TESTS += test-tui
endif

LIB_OBJECTS    := $(LIB_SOURCES:src/%.c=$(OBJDIR)/lib/%.o)
CLIENT_OBJECTS := $(CLIENT_SOURCES:clients/%.c=$(OBJDIR)/clients/%.o)
TEST_BINS      := $(TESTS:%=$(OUTDIR)/tests/%)

include rules.mk

.PHONY: all lib
all: lib $(BIN_TARGET) $(WATCH_UNIT)  ## Build the library and the binary (default)
lib: $(LIB_STATIC) $(LIB_SHARED) $(PC_FILE)  ## Build the library only

# Each test runs in a private HOME, without the session's bus or display.
.PHONY: tests test
tests test: $(TEST_BINS)  ## Build and run the hermetic tests
	@ran=0; failed=0; for t in $(TEST_BINS); do \
		box=$$(mktemp -d "$${TMPDIR:-/tmp}/busbar-test.XXXXXX") || exit 1; mkdir -p "$$box/run"; \
		env -i PATH="$$PATH" LC_ALL=C.UTF-8 HOME="$$box" TMPDIR="$$box" XDG_CONFIG_HOME="$$box/config" \
			XDG_STATE_HOME="$$box/state" XDG_CACHE_HOME="$$box/cache" XDG_DATA_HOME="$$box/data" \
			XDG_RUNTIME_DIR="$$box/run" G_DEBUG=fatal-criticals $$t || { failed=$$((failed + 1)); echo "FAIL: $$t" >&2; }; \
		ran=$$((ran + 1)); rm -rf "$$box"; done; \
	test $$ran -eq $(words $(TESTS)) && test $$failed -eq 0 && echo "tests: all $$ran binaries passed"

.PHONY: check layering-check blocking-check
check: layering-check blocking-check tests  ## Every check and the tests
layering-check:  ## Fail if a client reaches past <busbar.h>, or the library uses a toolkit
	@bad=0; \
	if grep -rnE '#include *[<"](gtk|adwaita|ncurses|curses)' src/; then echo "layering-check: no toolkit in src/" >&2; bad=1; fi; \
	if grep -rnE 'BUSBAR_COMPILATION|-private\.h"|#include *[<"](yaml|xf86drm|mcp)' clients/ | grep -vE 'busbar-(gtk|tui|cli)-private\.h'; then \
		echo "layering-check: clients/ may include only <busbar.h> and their toolkit" >&2; bad=1; fi; exit $$bad
# The threading rule, enforced: calls that can block live in the I/O
# helpers and the collectors, both of which only run on worker threads.
BLOCKING := (fopen|g_fopen|g_file_get_contents|g_file_set_contents[a-z_]*|g_file_test|g_dir_open|opendir|g_stat|g_mkdir_with_parents|g_spawn_[a-z_]*sync|g_bus_get_sync|g_[a-z_]+_sync|g_usleep|sleep|system|popen) *\(
blocking-check:  ## Fail if a call that can block is outside src/util/busbar-io.c and src/probe/
	@if grep -rnE '\b$(BLOCKING)' src/ clients/ --include='*.c' | grep -vE '^src/(util/busbar-io\.c|probe/)'; then \
		echo "blocking-check: nothing that blocks may run on the main thread (docs/architecture/threading.org)" >&2; exit 1; fi

.PHONY: print-deps show-config help
print-deps:  ## Print the Fedora packages busbar builds and runs with
	@echo "required: $(FEDORA_REQUIRED)"; echo "clients:  $(FEDORA_CLIENTS)"
	@echo "optional: $(FEDORA_OPTIONAL)"; echo "runtime:  $(FEDORA_RUNTIME)"
show-config:  ## Print what this build would contain
	@echo "busbar $(VERSION) ($(BUILD_TYPE)) GTK=$(GTK) TUI=$(TUI) DRM=$(DRM) MCP=$(MCP) ASAN=$(ASAN) UBSAN=$(UBSAN) PREFIX=$(PREFIX)"
help:  ## List the targets
	@grep -hE '^[a-z][a-z -]*:.*  ## ' Makefile rules.mk | sed -E 's/:.*  ## /\t/' | sort | expand -t 28

-include $(LIB_OBJECTS:.o=.d) $(CLIENT_OBJECTS:.o=.d) $(TEST_BINS:=.d)
