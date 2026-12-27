/* busbar-io-private.h - every call that can block, behind one guard
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nothing that can block runs on the main thread.  A function here that
 * touches a file calls busbar_io_assert_worker() first, which aborts the
 * program unless the calling thread was started by busbar_io_run_async().
 * Aborting is deliberate: a read that is quick on the author's machine is
 * the one that freezes a window on somebody's failing disk.
 */

#ifndef BUSBAR_IO_PRIVATE_H
#define BUSBAR_IO_PRIVATE_H

#include <gio/gio.h>

G_BEGIN_DECLS

/**
 * BusbarIoFunc: (skip)
 * @data: what was given to busbar_io_run_async()
 * @cancellable: (nullable): stops the work
 * @error: return location for an error
 *
 * Work for a worker thread.  It may block and must not touch anything the
 * main thread owns.
 *
 * Returns: (transfer full) (nullable): the result; %NULL with @error set
 *   on failure
 */
typedef gpointer (*BusbarIoFunc)(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
);

void
busbar_io_run_async(
	const gchar         *name,
	BusbarIoFunc         func,
	gpointer             data,
	GDestroyNotify       data_free,
	GDestroyNotify       result_free,
	guint                timeout_ms,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gpointer
busbar_io_run_finish(
	GAsyncResult  *result,
	GError       **error
);

gboolean
busbar_io_is_worker(void);

void
busbar_io_assert_worker(
	const gchar *what
);

gchar *
busbar_io_read(
	const gchar  *path,
	gsize         max_bytes,
	gsize        *length,
	GError      **error
);

GPtrArray *
busbar_io_list(
	const gchar *path
);

gboolean
busbar_io_make_folder(
	const gchar  *path,
	GError      **error
);

gboolean
busbar_io_write(
	const gchar  *path,
	const gchar  *contents,
	gssize        length,
	gint          mode,
	GError      **error
);

G_END_DECLS

#endif /* BUSBAR_IO_PRIVATE_H */
