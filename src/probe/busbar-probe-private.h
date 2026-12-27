/* busbar-probe-private.h - lets a test add a collector of its own
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_PROBE_PRIVATE_H
#define BUSBAR_PROBE_PRIVATE_H

#include "probe/busbar-part-private.h"
#include "probe/busbar-probe.h"

G_BEGIN_DECLS

void
busbar_probe_add_collector(
	BusbarProbe       *self,
	const gchar       *name,
	BusbarCollectFunc  func
);

G_END_DECLS

#endif /* BUSBAR_PROBE_PRIVATE_H */
