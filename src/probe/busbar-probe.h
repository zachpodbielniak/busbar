/* busbar-probe.h - scans the computer, never on the calling thread
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_PROBE_H
#define BUSBAR_PROBE_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <gio/gio.h>
#include "core/busbar-types.h"
#include "model/busbar-snapshot.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_PROBE (busbar_probe_get_type())
G_DECLARE_FINAL_TYPE(BusbarProbe, busbar_probe, BUSBAR, PROBE, GObject)

BusbarProbe *
busbar_probe_new(
	const gchar *root
);

void
busbar_probe_scan_async(
	BusbarProbe         *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

BusbarSnapshot *
busbar_probe_scan_finish(
	BusbarProbe   *self,
	GAsyncResult  *result,
	GError       **error
);

G_END_DECLS

#endif /* BUSBAR_PROBE_H */
