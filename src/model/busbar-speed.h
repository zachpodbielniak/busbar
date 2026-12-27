/* busbar-speed.h - link speeds, in the units each bus uses
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#ifndef BUSBAR_SPEED_H
#define BUSBAR_SPEED_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_SPEED (busbar_speed_get_type())

/**
 * BusbarSpeedKind:
 * @BUSBAR_SPEED_NONE: not reported
 * @BUSBAR_SPEED_USB: a USB signalling rate; the value is Mbps (1.5 is 1)
 * @BUSBAR_SPEED_PCIE: the value is the generation, with a width in lanes
 * @BUSBAR_SPEED_SATA: the value is the generation, 1 to 3
 * @BUSBAR_SPEED_MEMORY: the value is MT/s
 * @BUSBAR_SPEED_REFRESH: the value is a display's refresh rate in Hz
 * @BUSBAR_SPEED_NETWORK: the value is Mbps
 */
typedef enum
{
	BUSBAR_SPEED_NONE,
	BUSBAR_SPEED_USB,
	BUSBAR_SPEED_PCIE,
	BUSBAR_SPEED_SATA,
	BUSBAR_SPEED_MEMORY,
	BUSBAR_SPEED_REFRESH,
	BUSBAR_SPEED_NETWORK
} BusbarSpeedKind;

/**
 * BusbarSpeed:
 * @kind: which bus it belongs to; %BUSBAR_SPEED_NONE when not reported
 * @value: the speed, in the unit @kind says
 * @width: lanes, for PCIe
 *
 * How fast a link runs, or could.
 */
struct _BusbarSpeed
{
	BusbarSpeedKind kind;
	guint           value;
	guint           width;
};

GType
busbar_speed_get_type(void) G_GNUC_CONST;

BusbarSpeed *
busbar_speed_copy(
	const BusbarSpeed *self
);

void
busbar_speed_free(
	BusbarSpeed *self
);

void
busbar_speed_set(
	BusbarSpeed     *self,
	BusbarSpeedKind  kind,
	guint            value,
	guint            width
);

gboolean
busbar_speed_is_known(
	const BusbarSpeed *self
);

gboolean
busbar_speed_equal(
	const BusbarSpeed *a,
	const BusbarSpeed *b
);

guint64
busbar_speed_get_mbps(
	const BusbarSpeed *self
);

gchar *
busbar_speed_to_string(
	const BusbarSpeed *self
);

gchar *
busbar_speed_get_standard(
	const BusbarSpeed *self
);

gchar *
busbar_speed_compare_string(
	const BusbarSpeed *running,
	const BusbarSpeed *capable
);

gchar *
busbar_format_mbps(
	guint64 mbps
);

G_END_DECLS

#endif /* BUSBAR_SPEED_H */
