/* busbar-output.h - writes a finished text to a file or to stdout
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_OUTPUT_H
#define BUSBAR_OUTPUT_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <gio/gio.h>

G_BEGIN_DECLS

void
busbar_output_write_async(
	const gchar         *path,
	const gchar         *text,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_output_write_finish(
	GAsyncResult  *result,
	GError       **error
);

G_END_DECLS

#endif /* BUSBAR_OUTPUT_H */
