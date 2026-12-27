/* busbar-source.c - reading /sys, /proc and /run under a root folder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every function here blocks and so runs on a worker only.  A file that
 * is missing or refused reads as "not reported": sysfs differs between
 * kernels, and one missing file must not cost the rest of a scan.
 */

#define _GNU_SOURCE	/* strverscmp */

#include "probe/busbar-part-private.h"
#include "util/busbar-io-private.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The most any one file under /sys or /proc is read up to; the id lists
 * are the largest, at about 1.5 MB. */
#define MAX_FILE (8 * 1024 * 1024)

#define EXPAND(path, self, format) \
	G_STMT_START { \
		va_list args_; \
		g_autofree gchar *tail_ = NULL; \
		va_start(args_, format); \
		tail_ = g_strdup_vprintf(format, args_); \
		va_end(args_); \
		path = g_strconcat((self)->root, tail_, NULL); \
	} G_STMT_END

/* A small text file without surrounding space; NULL when it is missing,
 * empty or refused. */
gchar *
busbar_source_read(
	BusbarSource *self,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *raw = NULL;
	gchar *text;

	EXPAND(path, self, format);
	raw = busbar_io_read(path, MAX_FILE, NULL, NULL);
	if (raw == NULL)
		return NULL;
	text = g_utf8_make_valid(raw, -1);
	g_strstrip(text);
	if (*text == '\0')
		g_clear_pointer(&text, g_free);
	return text;
}

guint8 *
busbar_source_read_bytes(
	BusbarSource *self,
	gsize        *length,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;

	*length = 0;
	EXPAND(path, self, format);
	return (guint8 *)busbar_io_read(path, MAX_FILE, length, NULL);
}

/* A number at the start of a file, so "500mA" reads as 500. */
gint64
busbar_source_read_int(
	BusbarSource *self,
	guint         base,
	gint64        fallback,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	gchar *end = NULL;
	gint64 value;

	EXPAND(path, self, format);
	text = busbar_io_read(path, 4096, NULL, NULL);
	if (text == NULL)
		return fallback;
	value = g_ascii_strtoll(text, &end, base);
	return end == text ? fallback : value;
}

gboolean
busbar_source_exists(
	BusbarSource *self,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;

	busbar_io_assert_worker("busbar_source_exists");
	EXPAND(path, self, format);
	return access(path, F_OK) == 0;
}

/* The path with every link followed, as seen from inside the root. */
gchar *
busbar_source_resolve(
	BusbarSource *self,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;
	gchar *real;
	gchar *out;
	gsize skip = strlen(self->root);

	busbar_io_assert_worker("busbar_source_resolve");
	EXPAND(path, self, format);
	real = realpath(path, NULL);
	if (real == NULL)
		return NULL;
	out = g_strdup(strncmp(real, self->root, skip) == 0 ? real + skip : real);
	free(real);
	return out;
}

/* The last part of where a link points, as a driver's name. */
gchar *
busbar_source_link_name(
	BusbarSource *self,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *target = NULL;

	busbar_io_assert_worker("busbar_source_link_name");
	EXPAND(path, self, format);
	target = g_file_read_link(path, NULL);
	return target != NULL ? g_path_get_basename(target) : NULL;
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return strverscmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* The names in a folder in natural order; empty when it is missing. */
GPtrArray *
busbar_source_list(
	BusbarSource *self,
	const gchar  *format,
	...
){
	g_autofree gchar *path = NULL;
	GPtrArray *names;
	GDir *dir;
	const gchar *name;

	busbar_io_assert_worker("busbar_source_list");
	EXPAND(path, self, format);
	names = g_ptr_array_new_with_free_func(g_free);
	dir = g_dir_open(path, 0, NULL);
	if (dir == NULL)
		return names;
	while ((name = g_dir_read_name(dir)) != NULL)
		g_ptr_array_add(names, g_strdup(name));
	g_dir_close(dir);
	g_ptr_array_sort(names, compare_names);
	return names;
}

/* ── parts ───────────────────────────────────────────────────────────── */

static void
function_free(
	gpointer data
){
	BusbarFunction *function = (BusbarFunction *)data;

	g_free(function->port);
	g_free(function->root);
	g_free(function);
}

BusbarPart *
busbar_part_new(void)
{
	BusbarPart *self;

	self = g_new0(BusbarPart, 1);
	self->devices = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_device_unref);
	self->ports = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_port_unref);
	self->power = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_power_free);
	self->notes = g_ptr_array_new_with_free_func(g_free);
	self->functions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, function_free);
	self->behind = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->nets = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)busbar_net_link_free);
	self->health = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)busbar_health_free);
	return self;
}

void
busbar_part_free(
	BusbarPart *self
){
	g_ptr_array_unref(self->devices);
	g_ptr_array_unref(self->ports);
	g_ptr_array_unref(self->power);
	g_ptr_array_unref(self->notes);
	g_clear_pointer(&self->board, busbar_board_free);
	g_hash_table_unref(self->functions);
	g_hash_table_unref(self->behind);
	g_hash_table_unref(self->nets);
	g_hash_table_unref(self->health);
	g_free(self);
}
