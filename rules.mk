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

$(OBJDIR)/lib/%.o: src/%.c $(BUILD_FLAGS_STAMP) $(VERSION_H) | $(YAML_GLIB_LIB)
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

# yaml-glib is linked in privately: its symbols never clash with a host's
$(LIB_SHARED): $(LIB_OBJECTS) $(YAML_GLIB_LIB)
	$(CC) -shared -Wl,-soname,$(LIB_SONAME) -Wl,--exclude-libs,libyaml-glib-1.0.a \
		$(HARDEN_LDFLAGS) $(LDFLAGS_SAN) -o $@ $(LIB_OBJECTS) $(YAML_GLIB_LIB) $(LIB_PKG_LIBS) $(OPT_LIBS) -lm
	ln -sf $(notdir $@) $(OUTDIR)/$(LIB_SONAME)
	ln -sf $(LIB_SONAME) $(OUTDIR)/$(LIB_DEVLINK)

# the binary is linked from the archives, so a copy of it runs anywhere
$(BIN_TARGET): $(CLIENT_OBJECTS) $(LIB_STATIC) $(YAML_GLIB_LIB)
	$(CC) -pie $(HARDEN_LDFLAGS) $(LDFLAGS_SAN) -o $@ $^ $(LIB_PKG_LIBS) $(OPT_LIBS) $(GTK_LIBS) $(TUI_LIBS) -lm

# Tests link the static library, so they can also reach internal functions.
$(OUTDIR)/tests/%: tests/%.c $(LIB_STATIC) $(YAML_GLIB_LIB) $(BUILD_FLAGS_STAMP)
	@mkdir -p $(@D)
	$(CC) $(LIB_CFLAGS) -Itests -DBUSBAR_TEST_FIXTURES='"$(CURDIR)/tests/fixtures"' \
		-DBUSBAR_TEST_BINARY='"$(abspath $(BIN_TARGET))"' -MMD -MP $< -o $@ \
		$(LDFLAGS_SAN) $(LIB_STATIC) $(YAML_GLIB_LIB) $(LIB_PKG_LIBS) $(OPT_LIBS) -lm

# this one runs the binary
$(OUTDIR)/tests/test-cli $(OUTDIR)/tests/test-tui: | $(BIN_TARGET)

$(WATCH_UNIT): data/busbar-watch.service.in config.mk
	@mkdir -p $(@D)
	sed -e 's|@BINDIR@|$(BINDIR)|g' $< > $@

# this one is the client, with the test in place of main()
$(OUTDIR)/tests/test-gtk: tests/test-gtk.c $(filter-out %/main.o,$(CLIENT_OBJECTS)) $(LIB_STATIC) $(YAML_GLIB_LIB) $(BUILD_FLAGS_STAMP)
	@mkdir -p $(@D)
	$(CC) $(CLIENT_CFLAGS) $(GTK_CFLAGS) -DBUSBAR_COMPILATION -Isrc -Iclients -Itests -DBUSBAR_TEST_FIXTURES='"$(CURDIR)/tests/fixtures"' -MMD -MP \
		$(filter %.c %.o,$^) -o $@ $(LDFLAGS_SAN) $(LIB_STATIC) $(YAML_GLIB_LIB) $(LIB_PKG_LIBS) $(OPT_LIBS) $(GTK_LIBS) $(TUI_LIBS) -lm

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
	rm -f $(DESTDIR)$(PREFIX)/share/applications/org.busbar.Client.desktop
	rm -f $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/org.busbar.Client.svg
	rm -rf $(DESTDIR)$(INCLUDEDIR)/busbar-$(API_VERSION)
