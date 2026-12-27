/* busbar-fixture.h - builds a small computer out of files, and scans it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests run on their main thread and may block; only the library may not.
 */

#ifndef BUSBAR_FIXTURE_H
#define BUSBAR_FIXTURE_H

#include "busbar.h"
#include "probe/busbar-probe-private.h"

#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

/* Makes the tree a .tree file describes, and returns where it is. */
static inline gchar *
fixture_build(
	const gchar *name
){
	g_autofree gchar *file = g_build_filename(BUSBAR_TEST_FIXTURES, name, NULL);
	g_autofree gchar *text = NULL;
	g_auto(GStrv) lines = NULL;
	g_autoptr(GError) error = NULL;
	gchar *root = g_dir_make_tmp("busbar-tree.XXXXXX", &error);
	guint i;

	g_assert_no_error(error);
	g_file_get_contents(file, &text, NULL, &error);
	g_assert_no_error(error);
	lines = g_strsplit(text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		g_auto(GStrv) parts = lines[i][0] == '/' ? g_strsplit(lines[i], " ", 3) : NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *folder = NULL;

		if (parts == NULL)
			continue;
		g_assert_cmpuint(g_strv_length(parts), ==, 3);
		path = g_build_filename(root, parts[0], NULL);
		folder = g_path_get_dirname(path);
		g_assert_cmpint(g_mkdir_with_parents(folder, 0755), ==, 0);
		if (strcmp(parts[1], "->") == 0)
			g_assert_cmpint(symlink(parts[2], path), ==, 0);
		else if (strcmp(parts[1], ":") == 0)
		{
			g_auto(GStrv) hex = g_strsplit(parts[2], " ", -1);
			g_autoptr(GByteArray) bytes = g_byte_array_new();
			guint k;

			for (k = 0; hex[k] != NULL; k++)
			{
				guint8 one = (guint8)g_ascii_strtoull(hex[k], NULL, 16);

				g_byte_array_append(bytes, &one, 1);
			}
			g_assert_true(g_file_set_contents(path, (const gchar *)bytes->data, bytes->len, NULL));
		}
		else
		{
			g_autofree gchar *raw = g_strcompress(parts[2]);

			g_assert_true(g_file_set_contents(path, raw, -1, NULL));
		}
	}
	return root;
}

static inline void
fixture_on_scanned(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;

	*(BusbarSnapshot **)user_data = busbar_probe_scan_finish(BUSBAR_PROBE(source), result, &error);
	g_assert_no_error(error);
}

static inline BusbarSnapshot *
fixture_scan(
	const gchar *root
){
	g_autoptr(BusbarProbe) probe = busbar_probe_new(root);
	BusbarSnapshot *snapshot = NULL;

	busbar_probe_scan_async(probe, NULL, fixture_on_scanned, &snapshot);
	while (snapshot == NULL)
		g_main_context_iteration(NULL, TRUE);
	return snapshot;
}

/* Removes a tree made here; links are removed, never followed. */
static inline void
fixture_remove(
	const gchar *path
){
	GDir *dir = g_file_test(path, G_FILE_TEST_IS_SYMLINK) ? NULL : g_dir_open(path, 0, NULL);
	const gchar *name;

	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL)
	{
		g_autofree gchar *child = g_build_filename(path, name, NULL);

		fixture_remove(child);
	}
	if (dir != NULL)
		g_dir_close(dir);
	g_assert_cmpint(g_remove(path), ==, 0);
}

#endif /* BUSBAR_FIXTURE_H */
