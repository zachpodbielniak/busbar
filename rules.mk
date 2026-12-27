# rules.mk - generic build rules for busbar
#
# Copyright (C) 2026 Zach Podbielniak
# SPDX-License-Identifier: AGPL-3.0-or-later

.PHONY: FORCE
FORCE:

# Objects rebuild when the flags change, not only when sources do.
$(BUILD_FLAGS_STAMP): FORCE
	@mkdir -p $(OUTDIR)
	@printf '%s\n' '$(subst ','\'',$(CC) $(LIB_CFLAGS) | $(CLIENT_CFLAGS) | $(GTK) $(TUI) $(LDFLAGS_SAN))' > $@.tmp
	@if test -r $@ && cmp -s $@.tmp $@; then rm -f $@.tmp; else mv -f $@.tmp $@; fi

$(VERSION_H): src/busbar-version.h.in config.mk
	@mkdir -p $(@D)
	sed -e 's/@VERSION_MAJOR@/$(VERSION_MAJOR)/g' \
	    -e 's/@VERSION_MINOR@/$(VERSION_MINOR)/g' \
	    -e 's/@VERSION_MICRO@/$(VERSION_MICRO)/g' \
	    -e 's/@VERSION@/$(VERSION)/g' $< > $@

$(YAML_GLIB_LIB):
	@test -f $(YAML_GLIB_DIR)/Makefile || { echo "run: git submodule update --init" >&2; exit 1; }
	$(MAKE) -C $(YAML_GLIB_DIR) DEBUG=0 ASAN=0 UBSAN=0 BUILD_GIR=0 lib

ifeq ($(MCP),1)
$(MCP_GLIB_LIB):
	$(MAKE) -C $(MCP_GLIB_DIR) DEBUG=0 build/libmcp-glib-1.0.a
endif

$(OBJDIR)/lib/%.o: src/%.c $(BUILD_FLAGS_STAMP) $(VERSION_H) | $(DEP_LIBS)
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) -MMD -MP -c $< -o $@

$(OBJDIR)/clients/gtk/%.o: TOOLKIT_CFLAGS = $(GTK_CFLAGS)
$(OBJDIR)/clients/tui/%.o: TOOLKIT_CFLAGS = $(TUI_CFLAGS)
$(OBJDIR)/clients/%.o: clients/%.c $(BUILD_FLAGS_STAMP) $(VERSION_H)
	@mkdir -p $(@D)
	$(CC) $(CLIENT_CFLAGS) $(TOOLKIT_CFLAGS) -MMD -MP -c $< -o $@

$(LIB_STATIC): $(LIB_OBJECTS)
	@rm -f $@
	$(AR) rcs $@ $^

# the libraries in deps/ are linked in privately: their symbols never clash with a host's
$(LIB_SHARED): $(LIB_OBJECTS) $(DEP_LIBS)
	$(CC) -shared -Wl,-soname,$(LIB_SONAME) -Wl,--exclude-libs,libyaml-glib-1.0.a:libmcp-glib-1.0.a \
		$(HARDEN_LDFLAGS) $(LDFLAGS_SAN) -o $@ $(LIB_OBJECTS) $(DEP_LIBS) $(LIB_PKG_LIBS) $(OPT_LIBS) -lm
	ln -sf $(notdir $@) $(OUTDIR)/$(LIB_SONAME)
	ln -sf $(LIB_SONAME) $(OUTDIR)/$(LIB_DEVLINK)

# the binary is linked from the archives, so a copy of it runs anywhere
$(BIN_TARGET): $(CLIENT_OBJECTS) $(LIB_STATIC) $(DEP_LIBS)
	$(CC) -pie $(HARDEN_LDFLAGS) $(LDFLAGS_SAN) -o $@ $^ $(LIB_PKG_LIBS) $(OPT_LIBS) $(GTK_LIBS) $(TUI_LIBS) -lm

# Tests link the static library, so they can also reach internal functions.
$(OUTDIR)/tests/%: tests/%.c $(LIB_STATIC) $(DEP_LIBS) $(BUILD_FLAGS_STAMP)
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) -Itests -DBUSBAR_TEST_FIXTURES='"$(CURDIR)/tests/fixtures"' \
		-DBUSBAR_TEST_BINARY='"$(abspath $(BIN_TARGET))"' -MMD -MP $< -o $@ \
		$(TEST_LDFLAGS) $(LDFLAGS_SAN) $(LIB_STATIC) $(DEP_LIBS) $(LIB_PKG_LIBS) $(OPT_LIBS) -lm

# this one puts itself before the read that the collectors use, to hang it
$(OUTDIR)/tests/test-app: TEST_LDFLAGS = -Wl,--wrap=busbar_io_read

# this one runs the binary
$(OUTDIR)/tests/test-cli $(OUTDIR)/tests/test-tui $(OUTDIR)/tests/test-mcp: | $(BIN_TARGET)

$(WATCH_UNIT): data/busbar-watch.service.in config.mk
	@mkdir -p $(@D)
	sed -e 's|@BINDIR@|$(BINDIR)|g' $< > $@

# this one is the client, with the test in place of main()
$(OUTDIR)/tests/test-gtk: tests/test-gtk.c $(filter-out %/main.o,$(CLIENT_OBJECTS)) $(LIB_STATIC) $(DEP_LIBS) $(BUILD_FLAGS_STAMP)
	@mkdir -p $(@D)
	$(CC) $(CLIENT_CFLAGS) $(GTK_CFLAGS) -DBUSBAR_COMPILATION -Isrc -Iclients -Itests -DBUSBAR_TEST_FIXTURES='"$(CURDIR)/tests/fixtures"' -MMD -MP \
		$(filter %.c %.o,$^) -o $@ $(LDFLAGS_SAN) $(LIB_STATIC) $(DEP_LIBS) $(LIB_PKG_LIBS) $(OPT_LIBS) $(GTK_LIBS) $(TUI_LIBS) -lm

# ── introspection ──────────────────────────────────────────────────────
#
# Not part of `all`: only bindings need it.  A warning of the scanner is an
# error, as those of the compiler are.
$(GIR_FILE): $(PUBLIC_HEADERS) $(LIB_SOURCES) $(LIB_SHARED) $(VERSION_H)
	g-ir-scanner --quiet --warn-all --warn-error --no-libtool --namespace=Busbar --nsversion=$(API_VERSION) \
		--identifier-prefix=Busbar --symbol-prefix=busbar --c-include=busbar.h --pkg-export=busbar-$(API_VERSION) \
		--include=GObject-2.0 --include=Gio-2.0 --include=Json-1.0 --pkg=gio-2.0 --pkg=json-glib-1.0 \
		-DBUSBAR_COMPILATION -Isrc -I$(OUTDIR) --library=$(LIB_BASENAME:lib%=%) -L$(OUTDIR) --library-path=$(OUTDIR) \
		--output=$@ $(PUBLIC_HEADERS) $(VERSION_H) $(LIB_SOURCES)

$(TYPELIB): $(GIR_FILE)
	g-ir-compiler --shared-library=$(LIB_SONAME) --output=$@ $<

.PHONY: gir
gir: $(TYPELIB)  ## Build the GObject Introspection data

$(PC_FILE): busbar.pc.in config.mk
	@mkdir -p $(@D)
	sed -e 's|@PREFIX@|$(PREFIX)|g' -e 's|@LIBDIR@|$(LIBDIR)|g' -e 's|@INCLUDEDIR@|$(INCLUDEDIR)|g' \
	    -e 's|@VERSION@|$(VERSION)|g' -e 's|@API_VERSION@|$(API_VERSION)|g' $< > $@

.PHONY: clean clean-all
clean:  ## Remove this build type's output
	rm -rf $(OUTDIR)
clean-all:  ## Remove every build, and yaml-glib's
	rm -rf $(BUILDDIR)
	@if test -f $(YAML_GLIB_DIR)/Makefile; then $(MAKE) -C $(YAML_GLIB_DIR) clean-all; fi
	@if test -f $(MCP_GLIB_DIR)/Makefile; then $(MAKE) -C $(MCP_GLIB_DIR) clean; fi

.PHONY: install uninstall
install: all  ## Install the binary, library, headers, pkg-config file and user unit
	$(INSTALL) -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(LIBDIR) $(DESTDIR)$(PKGCONFIGDIR)
	$(INSTALL) -m 755 $(BIN_TARGET) $(DESTDIR)$(BINDIR)/busbar
	$(INSTALL) -m 755 $(LIB_SHARED) $(DESTDIR)$(LIBDIR)/
	$(INSTALL) -m 644 $(LIB_STATIC) $(DESTDIR)$(LIBDIR)/
	ln -sf $(notdir $(LIB_SHARED)) $(DESTDIR)$(LIBDIR)/$(LIB_SONAME)
	ln -sf $(LIB_SONAME) $(DESTDIR)$(LIBDIR)/$(LIB_DEVLINK)
	$(INSTALL) -m 644 $(PC_FILE) $(DESTDIR)$(PKGCONFIGDIR)/
	$(INSTALL) -D -m 644 $(WATCH_UNIT) $(DESTDIR)$(USERUNITDIR)/busbar-watch.service
	@if test -f $(TYPELIB); then \
		$(INSTALL) -D -m 644 $(GIR_FILE) $(DESTDIR)$(PREFIX)/share/gir-1.0/$(notdir $(GIR_FILE)) && \
		$(INSTALL) -D -m 644 $(TYPELIB) $(DESTDIR)$(LIBDIR)/girepository-1.0/$(notdir $(TYPELIB)); fi
ifeq ($(GTK),1)
	$(INSTALL) -D -m 644 data/org.busbar.Client.desktop $(DESTDIR)$(PREFIX)/share/applications/org.busbar.Client.desktop
	$(INSTALL) -D -m 644 data/org.busbar.Client.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/org.busbar.Client.svg
endif
	@for h in $(PUBLIC_HEADERS); do \
		$(INSTALL) -D -m 644 $$h $(DESTDIR)$(INCLUDEDIR)/busbar-$(API_VERSION)/$${h#src/} || exit 1; done
	$(INSTALL) -D -m 644 $(VERSION_H) $(DESTDIR)$(INCLUDEDIR)/busbar-$(API_VERSION)/busbar-version.h
uninstall:  ## Remove what install put in place
	rm -f $(DESTDIR)$(BINDIR)/busbar $(DESTDIR)$(LIBDIR)/$(LIB_BASENAME).* $(DESTDIR)$(PKGCONFIGDIR)/$(notdir $(PC_FILE))
	rm -f $(DESTDIR)$(USERUNITDIR)/busbar-watch.service
	rm -f $(DESTDIR)$(PREFIX)/share/gir-1.0/$(notdir $(GIR_FILE)) $(DESTDIR)$(LIBDIR)/girepository-1.0/$(notdir $(TYPELIB))
	rm -f $(DESTDIR)$(PREFIX)/share/applications/org.busbar.Client.desktop
	rm -f $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/org.busbar.Client.svg
	rm -rf $(DESTDIR)$(INCLUDEDIR)/busbar-$(API_VERSION)
