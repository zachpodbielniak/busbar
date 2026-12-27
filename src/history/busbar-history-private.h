/* busbar-history-private.h - what happened between two scans, and its log
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_HISTORY_PRIVATE_H
#define BUSBAR_HISTORY_PRIVATE_H

#include "busbar.h"

G_BEGIN_DECLS

/* Pure. */
GPtrArray *
busbar_history_diff(
	const BusbarSnapshot *before,
	const BusbarSnapshot *after,
	GPtrArray            *log,
	gint64                now,
	guint                 window,
	gboolean              woke
);

BusbarEvent *
busbar_history_from_line(
	const gchar *line
);

/* These block: worker threads only. */
gint
busbar_history_try_lock(
	const gchar *folder
);

gboolean
busbar_history_append(
	const gchar  *folder,
	GPtrArray    *events,
	GError      **error
);

GPtrArray *
busbar_history_load(
	const gchar *folder,
	gint64       since,
	guint        most,
	gboolean     tidy
);

G_END_DECLS

#endif /* BUSBAR_HISTORY_PRIVATE_H */
