/* busbar-device.h - a device, the port it is on, and what is known of both
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * These are reference-counted records with public fields.  A probe fills
 * one in before anybody else sees it; once it is in a #BusbarSnapshot it
 * never changes, so any thread may read it.
 */

#ifndef BUSBAR_DEVICE_H
#define BUSBAR_DEVICE_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"
#include "model/busbar-speed.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_DEVICE (busbar_device_get_type())
#define BUSBAR_TYPE_PORT   (busbar_port_get_type())

/**
 * BusbarBus:
 * @BUSBAR_BUS_SYSTEM: the board, the processor and the firmware
 * @BUSBAR_BUS_MEMORY: memory modules
 * @BUSBAR_BUS_USB: USB
 * @BUSBAR_BUS_PCIE: PCI and PCI Express
 * @BUSBAR_BUS_STORAGE: NVMe, SATA and card readers
 * @BUSBAR_BUS_BLUETOOTH: Bluetooth
 * @BUSBAR_BUS_DISPLAY: display outputs
 * @BUSBAR_BUS_AUDIO: sound built into the computer
 * @BUSBAR_BUS_NETWORK: network adapters inside the computer
 *
 * How a device is connected.
 */
typedef enum
{
	BUSBAR_BUS_SYSTEM,
	BUSBAR_BUS_MEMORY,
	BUSBAR_BUS_USB,
	BUSBAR_BUS_PCIE,
	BUSBAR_BUS_STORAGE,
	BUSBAR_BUS_BLUETOOTH,
	BUSBAR_BUS_DISPLAY,
	BUSBAR_BUS_AUDIO,
	BUSBAR_BUS_NETWORK
} BusbarBus;

/**
 * BusbarKind:
 * @BUSBAR_KIND_UNKNOWN: cannot tell
 * @BUSBAR_KIND_BOARD: the motherboard, or a laptop as a whole
 * @BUSBAR_KIND_PROCESSOR: the processor
 * @BUSBAR_KIND_FIRMWARE: the BIOS
 * @BUSBAR_KIND_MEMORY: a memory module
 * @BUSBAR_KIND_STORAGE: a drive
 * @BUSBAR_KIND_GRAPHICS: a graphics processor
 * @BUSBAR_KIND_MONITOR: a display
 * @BUSBAR_KIND_MOUSE: a mouse
 * @BUSBAR_KIND_KEYBOARD: a keyboard
 * @BUSBAR_KIND_GAMEPAD: a game controller
 * @BUSBAR_KIND_RECEIVER: the receiver of a wireless mouse or keyboard
 * @BUSBAR_KIND_PEN: a pen or tablet
 * @BUSBAR_KIND_MICROPHONE: a microphone
 * @BUSBAR_KIND_SPEAKER: a speaker or an audio interface
 * @BUSBAR_KIND_HEADPHONES: headphones, a headset or earbuds
 * @BUSBAR_KIND_SOUND: a sound chip
 * @BUSBAR_KIND_CAMERA: a camera
 * @BUSBAR_KIND_NETWORK: a network adapter
 * @BUSBAR_KIND_BLUETOOTH: a Bluetooth radio
 * @BUSBAR_KIND_PHONE: a phone or media player
 * @BUSBAR_KIND_PRINTER: a printer
 * @BUSBAR_KIND_HUB: a hub
 * @BUSBAR_KIND_CONTROLLER: a controller
 * @BUSBAR_KIND_OTHER: something else
 *
 * What a device is.
 */
typedef enum
{
	BUSBAR_KIND_UNKNOWN,
	BUSBAR_KIND_BOARD,
	BUSBAR_KIND_PROCESSOR,
	BUSBAR_KIND_FIRMWARE,
	BUSBAR_KIND_MEMORY,
	BUSBAR_KIND_STORAGE,
	BUSBAR_KIND_GRAPHICS,
	BUSBAR_KIND_MONITOR,
	BUSBAR_KIND_MOUSE,
	BUSBAR_KIND_KEYBOARD,
	BUSBAR_KIND_GAMEPAD,
	BUSBAR_KIND_RECEIVER,
	BUSBAR_KIND_PEN,
	BUSBAR_KIND_MICROPHONE,
	BUSBAR_KIND_SPEAKER,
	BUSBAR_KIND_HEADPHONES,
	BUSBAR_KIND_SOUND,
	BUSBAR_KIND_CAMERA,
	BUSBAR_KIND_NETWORK,
	BUSBAR_KIND_BLUETOOTH,
	BUSBAR_KIND_PHONE,
	BUSBAR_KIND_PRINTER,
	BUSBAR_KIND_HUB,
	BUSBAR_KIND_CONTROLLER,
	BUSBAR_KIND_OTHER
} BusbarKind;

/**
 * BusbarLimit:
 * @BUSBAR_LIMIT_NONE: the link is not held back
 * @BUSBAR_LIMIT_PORT: the port or slot cannot go faster
 * @BUSBAR_LIMIT_HUB: a slower hub is in between
 * @BUSBAR_LIMIT_CABLE: the port could go faster, so the cable or an
 *   adapter is likely
 * @BUSBAR_LIMIT_UNKNOWN: held back, but nothing says by what
 *
 * Which part keeps a link below what the device can do.
 */
typedef enum
{
	BUSBAR_LIMIT_NONE,
	BUSBAR_LIMIT_PORT,
	BUSBAR_LIMIT_HUB,
	BUSBAR_LIMIT_CABLE,
	BUSBAR_LIMIT_UNKNOWN
} BusbarLimit;

/**
 * BusbarLanes:
 * @BUSBAR_LANES_UNKNOWN: cannot tell, or no PCIe is involved
 * @BUSBAR_LANES_CPU: straight from the processor
 * @BUSBAR_LANES_CHIPSET: from the chipset, which shares one link to the
 *   processor among everything behind it
 *
 * Where a device's PCIe lanes come from.
 */
typedef enum
{
	BUSBAR_LANES_UNKNOWN,
	BUSBAR_LANES_CPU,
	BUSBAR_LANES_CHIPSET
} BusbarLanes;

/**
 * BusbarPlacement:
 * @BUSBAR_PLACEMENT_UNKNOWN: cannot tell
 * @BUSBAR_PLACEMENT_BACK: the back panel
 * @BUSBAR_PLACEMENT_FRONT: the front panel
 * @BUSBAR_PLACEMENT_SIDE: a side of a laptop
 * @BUSBAR_PLACEMENT_INTERNAL: inside the computer
 *
 * Where a device is plugged in.
 */
typedef enum
{
	BUSBAR_PLACEMENT_UNKNOWN,
	BUSBAR_PLACEMENT_BACK,
	BUSBAR_PLACEMENT_FRONT,
	BUSBAR_PLACEMENT_SIDE,
	BUSBAR_PLACEMENT_INTERNAL
} BusbarPlacement;

/**
 * BusbarPortKind:
 * @BUSBAR_PORT_OTHER: something else
 * @BUSBAR_PORT_USB: a USB socket
 * @BUSBAR_PORT_USB_INTERNAL: USB wired inside the computer
 * @BUSBAR_PORT_PCIE: a PCIe or M.2 slot
 * @BUSBAR_PORT_SATA: a SATA controller
 * @BUSBAR_PORT_BLUETOOTH: a Bluetooth radio
 * @BUSBAR_PORT_DISPLAY: a display output
 * @BUSBAR_PORT_MEMORY: the memory slots
 *
 * What a port is.
 */
typedef enum
{
	BUSBAR_PORT_OTHER,
	BUSBAR_PORT_USB,
	BUSBAR_PORT_USB_INTERNAL,
	BUSBAR_PORT_PCIE,
	BUSBAR_PORT_SATA,
	BUSBAR_PORT_BLUETOOTH,
	BUSBAR_PORT_DISPLAY,
	BUSBAR_PORT_MEMORY
} BusbarPortKind;

/**
 * BusbarHealthStatus:
 * @BUSBAR_HEALTH_UNKNOWN: the drive or the system does not say
 * @BUSBAR_HEALTH_GOOD: the drive reports no problem
 * @BUSBAR_HEALTH_WARNING: the drive warns about itself
 * @BUSBAR_HEALTH_FAILING: the drive says it is failing
 *
 * What a drive says about itself.
 */
typedef enum
{
	BUSBAR_HEALTH_UNKNOWN,
	BUSBAR_HEALTH_GOOD,
	BUSBAR_HEALTH_WARNING,
	BUSBAR_HEALTH_FAILING
} BusbarHealthStatus;

/**
 * BusbarFact:
 * @name: what it is, as "Part number"
 * @value: its value
 * @is_private: holds a serial number or an address: left out of every
 *   output unless the user asks for ids
 *
 * One more thing known about a device.
 */
struct _BusbarFact
{
	gchar    *name;
	gchar    *value;
	gboolean  is_private;
};

/**
 * BusbarNetLink:
 * @interface: the system's name for it, as "enp5s0"
 * @is_wireless: whether it is Wi-Fi
 * @is_up: whether there is a link
 * @duplex: 2 for full, 1 for half, 0 when not reported
 * @mbps: the speed (Wi-Fi: receiving), 0 when not reported
 * @tx_mbps: Wi-Fi's sending speed, 0 when not reported
 * @max_mbps: the fastest the adapter supports, 0 when not reported
 * @partner_mbps: the fastest the other end offers, 0 when not reported
 * @rx_packets: packets received since the adapter came up
 * @tx_packets: packets sent
 * @rx_errors: receive errors
 * @tx_errors: send errors
 * @signal_dbm: Wi-Fi signal in dBm, 0 when not reported
 * @channel: Wi-Fi channel, 0 when not reported
 * @band: (nullable): as "5 GHz"
 * @standard: (nullable): as "Wi-Fi 6 (802.11ax)"
 *
 * A network adapter's link as it is now.
 */
struct _BusbarNetLink
{
	gchar    *interface;
	gboolean  is_wireless;
	gboolean  is_up;
	guint     duplex;
	guint     mbps;
	guint     tx_mbps;
	guint     max_mbps;
	guint     partner_mbps;
	guint64   rx_packets;
	guint64   tx_packets;
	guint64   rx_errors;
	guint64   tx_errors;
	gint      signal_dbm;
	guint     channel;
	gchar    *band;
	gchar    *standard;
};

/**
 * BusbarHealth:
 * @status: the verdict
 * @temperature_c: degrees Celsius, %G_MININT when not reported
 * @wear_percent: rated endurance used, -1 when not reported (it can pass 100)
 * @spare_percent: spare blocks left, -1 when not reported
 * @power_on_hours: hours of use, -1 when not reported
 * @media_errors: unrecovered errors, -1 when not reported
 * @note: (nullable): why values are missing
 *
 * A drive's report about itself.
 */
struct _BusbarHealth
{
	BusbarHealthStatus  status;
	gint                temperature_c;
	gint                wear_percent;
	gint                spare_percent;
	gint64              power_on_hours;
	gint64              media_errors;
	gchar              *note;
};

/**
 * BusbarPort:
 * @id: stable while the hardware is the same
 * @name: as "USB 3.1"
 * @kind: what it is
 * @bus: its bus
 * @capable: the best it can do
 * @spec: (nullable): one line about it
 * @parent: (nullable): the port or device this one is behind
 * @is_free: a person could plug something in here and nothing is
 * @placement: where it is
 *
 * Where devices attach.
 */
struct _BusbarPort
{
	gchar           *id;
	gchar           *name;
	BusbarPortKind   kind;
	BusbarBus        bus;
	BusbarSpeed      capable;
	gchar           *spec;
	gchar           *parent;
	gboolean         is_free;
	BusbarPlacement  placement;
	/*< private >*/
	gint             ref_count;
};

/**
 * BusbarDevice:
 * @id: busbar's own id, stable across scans while the device stays where
 *   it is; it can hold an address, so it is private: show @handle
 * @handle: a short name for it that holds nothing private ("d-3f2a1b9c")
 * @name: its name, or the one the user gave it
 * @model: its own name, whatever the user called it
 * @kind: what it is
 * @bus: how it is connected
 * @bus_label: as "USB 3.2 Gen 2, UASP"
 * @port: (nullable): the id of its port
 * @parent: (nullable): the id of the device it is behind (a hub)
 * @running: the speed it runs at
 * @capable: the best it could do
 * @is_estimate: @capable was worked out rather than read
 * @limit: what holds it back
 * @idles_down: it lowers its PCIe generation when idle, which is normal
 * @vendor_id: vendor id, 0 when it has none
 * @product_id: product id
 * @maker: (nullable): who made it
 * @driver: (nullable): the kernel driver
 * @has_driver: whether something drives it
 * @is_removable: whether it can be ejected
 * @is_hidden: plumbing that is not listed unless asked for
 * @is_connected: %FALSE for a paired Bluetooth device that is away
 * @polling_hz: how often an input device is asked, 0 when not reported
 * @battery: percent, -1 when not reported
 * @power_ma: what it may draw from USB, 0 when not reported
 * @lanes_from: where its PCIe lanes come from
 * @slot: (nullable): the slot's name on the board
 * @placement: where it is plugged in
 * @size_bytes: a drive's capacity, 0 when not reported
 * @block: (nullable): a drive's block device, as "sda"
 * @net: (nullable): its link, for a network adapter
 * @health: (nullable): its report, for a drive
 * @facts: (element-type BusbarFact): what else is known, in order
 *
 * A device.
 */
struct _BusbarDevice
{
	gchar           *id;
	gchar           *handle;
	gchar           *name;
	gchar           *model;
	BusbarKind       kind;
	BusbarBus        bus;
	gchar           *bus_label;
	gchar           *port;
	gchar           *parent;
	BusbarSpeed      running;
	BusbarSpeed      capable;
	gboolean         is_estimate;
	BusbarLimit      limit;
	gboolean         idles_down;
	guint            vendor_id;
	guint            product_id;
	gchar           *maker;
	gchar           *driver;
	gboolean         has_driver;
	gboolean         is_removable;
	gboolean         is_hidden;
	gboolean         is_connected;
	guint            polling_hz;
	gint             battery;
	guint            power_ma;
	BusbarLanes      lanes_from;
	gchar           *slot;
	BusbarPlacement  placement;
	guint64          size_bytes;
	gchar           *block;
	BusbarNetLink   *net;
	BusbarHealth    *health;
	GPtrArray       *facts;
	/*< private >*/
	gint             ref_count;
};

GType
busbar_device_get_type(void) G_GNUC_CONST;

BusbarDevice *
busbar_device_new(
	const gchar *id,
	const gchar *name,
	BusbarKind   kind,
	BusbarBus    bus
);

BusbarDevice *
busbar_device_ref(
	BusbarDevice *self
);

void
busbar_device_unref(
	BusbarDevice *self
);

BusbarDevice *
busbar_device_dup(
	const BusbarDevice *self
);

void
busbar_device_add_fact(
	BusbarDevice *self,
	const gchar  *name,
	const gchar  *value,
	gboolean      is_private
);

const gchar *
busbar_device_get_fact(
	const BusbarDevice *self,
	const gchar        *name
);

gboolean
busbar_device_is_slow(
	const BusbarDevice *self
);

gboolean
busbar_device_wifi_has_enough_lanes(
	const BusbarDevice *self
);

gboolean
busbar_device_is_integrated_graphics(
	const BusbarDevice *self
);

GType
busbar_port_get_type(void) G_GNUC_CONST;

BusbarPort *
busbar_port_new(
	const gchar    *id,
	const gchar    *name,
	BusbarPortKind  kind,
	BusbarBus       bus
);

BusbarPort *
busbar_port_ref(
	BusbarPort *self
);

void
busbar_port_unref(
	BusbarPort *self
);

const gchar *
busbar_bus_get_label(
	BusbarBus bus
);

const gchar *
busbar_kind_get_label(
	BusbarKind kind
);

const gchar *
busbar_kind_get_group(
	BusbarKind kind
);

const gchar *
busbar_kind_get_icon_name(
	BusbarKind kind
);

const gchar *
busbar_limit_get_label(
	BusbarLimit limit
);

const gchar *
busbar_lanes_get_label(
	BusbarLanes lanes
);

const gchar *
busbar_placement_get_label(
	BusbarPlacement placement
);

const gchar *
busbar_health_status_get_label(
	BusbarHealthStatus status
);

BusbarNetLink *
busbar_net_link_new(
	const gchar *interface
);

void
busbar_net_link_free(
	BusbarNetLink *self
);

BusbarHealth *
busbar_health_new(void);

void
busbar_health_free(
	BusbarHealth *self
);

gchar *
busbar_net_link_to_string(
	const BusbarNetLink *self
);

gchar *
busbar_device_get_identity(
	const BusbarDevice *self
);

gchar *
busbar_port_get_identity(
	const BusbarPort *self
);

gboolean
busbar_placement_from_name(
	const gchar     *name,
	BusbarPlacement *placement
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarNetLink, busbar_net_link_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarHealth, busbar_health_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarDevice, busbar_device_unref)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarPort, busbar_port_unref)

G_END_DECLS

#endif /* BUSBAR_DEVICE_H */
