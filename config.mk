# config.mk - build configuration for busbar
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Three-file layout: this file describes the build, rules.mk holds the
# generic rules, the Makefile lists sources and targets.  Library first:
# all logic is in libbusbar-1.0; the `busbar` binary is presentation only.

# ── Project ────────────────────────────────────────────────────────────
PROJECT_NAME  := busbar
VERSION_MAJOR := 0
VERSION_MINOR := 5
VERSION_MICRO := 0
VERSION       := $(VERSION_MAJOR).$(VERSION_MINOR).$(VERSION_MICRO)
API_VERSION   := 1.0

# ── Install paths ──────────────────────────────────────────────────────
PREFIX       ?= /usr/local
BINDIR       ?= $(PREFIX)/bin
LIBDIR       ?= $(PREFIX)/$(shell if [ -d /usr/lib64 ]; then echo lib64; else echo lib; fi)
INCLUDEDIR   ?= $(PREFIX)/include
DATADIR      ?= $(PREFIX)/share
PKGCONFIGDIR  = $(LIBDIR)/pkgconfig
GIRDIR        = $(DATADIR)/gir-1.0
TYPELIBDIR    = $(LIBDIR)/girepository-1.0

# ── Toolchain ──────────────────────────────────────────────────────────
CC         := gcc
AR         := ar
PKG_CONFIG ?= pkg-config
INSTALL    := install
CSTD       := -std=gnu89
WARNINGS   := -Wall -Wextra -Wformat=2 -Wformat-security -Wshadow \
              -Wmissing-prototypes -Wstrict-prototypes -Wnull-dereference
# busbar shows names that arrive from whatever is plugged in, so hardening
# is part of the build and never removed to silence something.
HARDEN_CFLAGS  := -fstack-protector-strong -fstack-clash-protection
HARDEN_LDFLAGS := -Wl,-z,relro,-z,now -Wl,-z,noexecstack
ARCH := $(shell uname -m)
ifeq ($(ARCH),x86_64)
    HARDEN_CFLAGS += -fcf-protection=full
endif
ifeq ($(ARCH),aarch64)
    HARDEN_CFLAGS += -mbranch-protection=standard
endif

DEBUG ?= 0
ASAN  ?= 0
UBSAN ?= 0

ifeq ($(DEBUG),1)
    BUILD_TYPE := debug
    CFLAGS_OPT := -O0 -g3 -DBUSBAR_DEBUG
else
    BUILD_TYPE := release
    CFLAGS_OPT := -O2 -g -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3
endif
ifeq ($(ASAN),1)
    CFLAGS_SAN  += -fsanitize=address -fno-omit-frame-pointer
    LDFLAGS_SAN += -fsanitize=address
endif
ifeq ($(UBSAN),1)
    CFLAGS_SAN  += -fsanitize=undefined -fno-sanitize-recover=undefined
    LDFLAGS_SAN += -fsanitize=undefined
endif

BUILDDIR := build
OUTDIR   := $(BUILDDIR)/$(BUILD_TYPE)
OBJDIR   := $(OUTDIR)/obj
BUILD_FLAGS_STAMP := $(OUTDIR)/.build-flags

# pkg-config output as system includes: our warning flags are for our code
pkg_cflags = $(patsubst -I/%,-isystem /%,$(shell $(PKG_CONFIG) --cflags $(1) 2>/dev/null))
pkg_libs   = $(shell $(PKG_CONFIG) --libs $(1) 2>/dev/null)
pkg_exists = $(shell $(PKG_CONFIG) --exists $(1) 2>/dev/null && echo 1 || echo 0)

# ── Library dependencies (no toolkit here, ever) ───────────────────────
LIB_PKG_DEPS   := glib-2.0 gobject-2.0 gio-2.0 gio-unix-2.0 json-glib-1.0 yaml-0.1
LIB_PKG_CFLAGS := $(call pkg_cflags,$(LIB_PKG_DEPS))
LIB_PKG_LIBS   := $(call pkg_libs,$(LIB_PKG_DEPS))

YAML_GLIB_DIR := deps/yaml-glib
YAML_GLIB_LIB := $(YAML_GLIB_DIR)/build/release/libyaml-glib-1.0.a

# DRM=0|1  display refresh rates through libdrm; without it a display is
#          listed with its name and connector only.  Auto-detected.
DRM ?= $(call pkg_exists,libdrm)
ifeq ($(DRM),1)
    OPT_CFLAGS += -DBUSBAR_HAVE_DRM=1 $(call pkg_cflags,libdrm)
    OPT_LIBS   += $(call pkg_libs,libdrm)
endif

# MCP=0|1  `busbar mcp`, which answers AI agents, through mcp-glib.  It is
#          linked in privately; with 0 the library says it has none.
MCP_PKG_DEPS := libsoup-3.0 libdex-1
MCP_GLIB_DIR := deps/mcp-glib
MCP ?= $(if $(wildcard $(MCP_GLIB_DIR)/Makefile),$(call pkg_exists,$(MCP_PKG_DEPS)),0)
ifeq ($(MCP),1)
    MCP_GLIB_LIB := $(MCP_GLIB_DIR)/build/libmcp-glib-1.0.a
    OPT_CFLAGS += -DBUSBAR_HAVE_MCP=1 -isystem $(MCP_GLIB_DIR)/src $(call pkg_cflags,$(MCP_PKG_DEPS))
    OPT_LIBS   += $(call pkg_libs,$(MCP_PKG_DEPS))
endif
# the archives inside libbusbar, in link order
DEP_LIBS := $(MCP_GLIB_LIB) $(YAML_GLIB_LIB)

# ── Frontends (binary only) ────────────────────────────────────────────
#
# Auto-detected.  A build with both off still gives the library and the
# command line, and is part of the release gate (it proves the layering).
GTK_PKG_DEPS := gtk4 libadwaita-1
TUI_PKG_DEPS := ncursesw
GTK ?= $(call pkg_exists,$(GTK_PKG_DEPS))
TUI ?= $(call pkg_exists,$(TUI_PKG_DEPS))
ifeq ($(GTK),1)
    GTK_CFLAGS := $(call pkg_cflags,$(GTK_PKG_DEPS))
    GTK_LIBS   := $(call pkg_libs,$(GTK_PKG_DEPS))
    CLIENT_DEFS += -DBUSBAR_HAVE_GTK=1
endif
ifeq ($(TUI),1)
    TUI_CFLAGS := $(call pkg_cflags,$(TUI_PKG_DEPS))
    TUI_LIBS   := $(call pkg_libs,$(TUI_PKG_DEPS))
    CLIENT_DEFS += -DBUSBAR_HAVE_TUI=1
endif

# ── Flags ──────────────────────────────────────────────────────────────
CFLAGS_BASE = $(CSTD) $(WARNINGS) $(HARDEN_CFLAGS) $(CFLAGS_OPT) $(CFLAGS_SAN) -fPIC
LIB_CFLAGS  = $(CFLAGS_BASE) -DBUSBAR_COMPILATION -DG_LOG_DOMAIN=\"busbar\" \
              -DBUSBAR_DATADIR=\"$(DATADIR)/busbar\" \
              -Isrc -I$(OUTDIR) -isystem $(YAML_GLIB_DIR)/src $(LIB_PKG_CFLAGS) $(OPT_CFLAGS)
# clients see the public umbrella header and their own toolkit, nothing else
CLIENT_CFLAGS = $(CFLAGS_BASE) -DG_LOG_DOMAIN=\"busbar\" $(CLIENT_DEFS) \
                -Isrc -I$(OUTDIR) -Iclients $(LIB_PKG_CFLAGS)

# ── Outputs ────────────────────────────────────────────────────────────
LIB_BASENAME := libbusbar-$(API_VERSION)
LIB_STATIC   := $(OUTDIR)/$(LIB_BASENAME).a
LIB_SONAME   := $(LIB_BASENAME).so.0
LIB_SHARED   := $(OUTDIR)/$(LIB_BASENAME).so.$(VERSION)
LIB_DEVLINK  := $(LIB_BASENAME).so
PC_FILE      := $(OUTDIR)/busbar-$(API_VERSION).pc
GIR_FILE     := $(OUTDIR)/Busbar-$(API_VERSION).gir
TYPELIB      := $(OUTDIR)/Busbar-$(API_VERSION).typelib
WATCH_UNIT   := $(OUTDIR)/busbar-watch.service
USERUNITDIR  ?= $(PREFIX)/lib/systemd/user
BIN_TARGET   := $(OUTDIR)/busbar
VERSION_H    := $(OUTDIR)/busbar-version.h

# ── Fedora packages ────────────────────────────────────────────────────
FEDORA_REQUIRED := gcc make pkgconf-pkg-config glib2-devel json-glib-devel libyaml-devel
FEDORA_CLIENTS  := gtk4-devel libadwaita-devel ncurses-devel
FEDORA_OPTIONAL := libdrm-devel libsoup3-devel libdex-devel gobject-introspection-devel
FEDORA_RUNTIME  := hwdata iw udisks2 bluez
