/* busbar-fleet-private.h - reads and writes the shared folder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_FLEET_PRIVATE_H
#define BUSBAR_FLEET_PRIVATE_H

#include "busbar.h"

G_BEGIN_DECLS

BusbarMachine *
busbar_machine_from_json(
	const gchar *name,
	const gchar *text
);

gchar *
busbar_fleet_file_name(
	const gchar *name
);

/* Blocks: worker threads only. */
GPtrArray *
busbar_fleet_load(
	const gchar *folder
);

G_END_DECLS

#endif /* BUSBAR_FLEET_PRIVATE_H */
