/* busbar-monitor-private.h - says when the hardware changed
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_MONITOR_PRIVATE_H
#define BUSBAR_MONITOR_PRIVATE_H

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct _BusbarMonitor BusbarMonitor;

typedef void (*BusbarMonitorFunc)(gpointer user_data);

BusbarMonitor *
busbar_monitor_new(
	BusbarMonitorFunc callback,
	gpointer          user_data
);

void
busbar_monitor_free(
	BusbarMonitor *self
);

/* How long to wait before telling, for a kernel message; 0 to ignore it. */
guint
busbar_monitor_judge(
	const gchar *message,
	gsize        length
);

G_END_DECLS

#endif /* BUSBAR_MONITOR_PRIVATE_H */
