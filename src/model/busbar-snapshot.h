/* busbar-snapshot.h - everything a scan saw at one moment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#ifndef BUSBAR_SNAPSHOT_H
#define BUSBAR_SNAPSHOT_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"
#include "model/busbar-device.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_SNAPSHOT (busbar_snapshot_get_type())

/**
 * BusbarSlot:
 * @name: the name printed on the board, as "PCIE1"
 * @is_m2: an M.2 socket rather than a PCIe slot
 * @width: lanes it is wired for, 0 when not reported
 * @in_use: whether the firmware says something is in it
 * @root: (nullable): the PCI address of its root port
 * @lanes_from: where its lanes come from
 *
 * A slot from the firmware's table.
 */
struct _BusbarSlot
{
	gchar       *name;
	gboolean     is_m2;
	guint        width;
	gboolean     in_use;
	gchar       *root;
	BusbarLanes  lanes_from;
};

/**
 * BusbarBoard:
 * @maker: (nullable): who made the board
 * @model: (nullable): its model
 * @version: (nullable): its revision
 * @product: (nullable): the computer it is in, as "Laptop 13"
 * @cpu: (nullable): the processor's name
 * @chipset: (nullable): as "B850"
 * @chipset_link: the chipset's one link to the processor
 * @is_portable: a laptop or tablet
 * @slots: (element-type BusbarSlot): its slots
 *
 * The motherboard.
 */
struct _BusbarBoard
{
	gchar       *maker;
	gchar       *model;
	gchar       *version;
	gchar       *product;
	gchar       *cpu;
	gchar       *chipset;
	BusbarSpeed  chipset_link;
	gboolean     is_portable;
	GPtrArray   *slots;
};

/**
 * BusbarPowerKind:
 * @BUSBAR_POWER_USB_C: a USB-C socket
 * @BUSBAR_POWER_BATTERY: the computer's battery
 * @BUSBAR_POWER_MAINS: a power supply that is not USB-C
 */
typedef enum
{
	BUSBAR_POWER_USB_C,
	BUSBAR_POWER_BATTERY,
	BUSBAR_POWER_MAINS
} BusbarPowerKind;

/**
 * BusbarPower:
 * @kind: what it is
 * @name: as "USB-C 3"
 * @is_connected: something is plugged into it, or it supplies power
 * @status: (nullable): as "Charging the computer"
 * @data_role: (nullable): "host" or "device"
 * @power_role: (nullable): "source" or "sink"
 * @mode: (nullable): how power was agreed, as "USB Power Delivery"
 * @millivolts: voltage now, 0 when not reported
 * @milliamps: current now, 0 when not reported
 * @offered_mw: the most the other side offers, 0 when not reported
 * @wanted_mw: the most this side asks for, 0 when not reported
 * @offers: (element-type utf8): what the other side offers, as "20 V, 5 A (100 W)"
 * @cable: (nullable): what the cable says about itself
 * @capacity: battery charge in percent, -1 when not reported
 * @health: battery capacity now against new, in percent, -1 when not reported
 * @cycles: battery charge cycles, -1 when not reported
 *
 * A place power goes in or out.
 */
struct _BusbarPower
{
	BusbarPowerKind  kind;
	gchar           *name;
	gboolean         is_connected;
	gchar           *status;
	gchar           *data_role;
	gchar           *power_role;
	gchar           *mode;
	guint            millivolts;
	guint            milliamps;
	guint            offered_mw;
	guint            wanted_mw;
	GPtrArray       *offers;
	gchar           *cable;
	gint             capacity;
	gint             health;
	gint             cycles;
};

/**
 * BusbarSnapshot:
 * @taken_at: when, in Unix seconds
 * @host: (nullable): the computer's name
 * @devices: (element-type BusbarDevice): the devices, by bus then name
 * @ports: (element-type BusbarPort): the ports
 * @power: (element-type BusbarPower): USB-C sockets, batteries and supplies
 * @board: (nullable): the motherboard
 * @notes: (element-type utf8): what could not be read, and why
 *
 * What a scan saw.  It never changes.
 */
struct _BusbarSnapshot
{
	gint64       taken_at;
	gchar       *host;
	GPtrArray   *devices;
	GPtrArray   *ports;
	GPtrArray   *power;
	BusbarBoard *board;
	GPtrArray   *notes;
	/*< private >*/
	gint         ref_count;
};

GType
busbar_snapshot_get_type(void) G_GNUC_CONST;

BusbarSnapshot *
busbar_snapshot_new(void);

BusbarSnapshot *
busbar_snapshot_ref(
	BusbarSnapshot *self
);

void
busbar_snapshot_unref(
	BusbarSnapshot *self
);

BusbarDevice *
busbar_snapshot_get_device(
	const BusbarSnapshot *self,
	const gchar          *id
);

BusbarPort *
busbar_snapshot_get_port(
	const BusbarSnapshot *self,
	const gchar          *id
);

BusbarDevice *
busbar_snapshot_find_device(
	const BusbarSnapshot  *self,
	const gchar           *text,
	GError               **error
);

BusbarBoard *
busbar_board_new(void);

void
busbar_board_free(
	BusbarBoard *self
);

BusbarSlot *
busbar_board_add_slot(
	BusbarBoard *self,
	const gchar *name
);

BusbarPower *
busbar_power_new(
	BusbarPowerKind  kind,
	const gchar     *name
);

void
busbar_power_free(
	BusbarPower *self
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarSnapshot, busbar_snapshot_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarBoard, busbar_board_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarPower, busbar_power_free)

G_END_DECLS

#endif /* BUSBAR_SNAPSHOT_H */
