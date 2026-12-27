/* busbar-fleet.h - the other computers that share a folder with this one
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_FLEET_H
#define BUSBAR_FLEET_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_MACHINE (busbar_machine_get_type())

/**
 * BusbarMachine:
 * @name: its name, from its file's
 * @taken_at: when it last wrote, in Unix seconds, or 0
 * @devices: how many devices it has
 * @links: how many links with a known speed
 * @full: how many of them run at full speed
 * @bad: how many problems
 * @warnings: how many warnings
 * @notes: how many notes
 * @worst: (nullable): its worst issue, in one line
 *
 * What one computer said about itself.
 */
struct _BusbarMachine
{
	gchar  *name;
	gint64  taken_at;
	guint   devices;
	guint   links;
	guint   full;
	guint   bad;
	guint   warnings;
	guint   notes;
	gchar  *worst;
};

GType
busbar_machine_get_type(void) G_GNUC_CONST;

BusbarMachine *
busbar_machine_copy(
	const BusbarMachine *self
);

void
busbar_machine_free(
	BusbarMachine *self
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarMachine, busbar_machine_free)

G_END_DECLS

#endif /* BUSBAR_FLEET_H */
