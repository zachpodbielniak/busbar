/* busbar-device.c - a device, the port it is on, and what is known of both
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#include "busbar.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(BusbarDevice, busbar_device, busbar_device_ref, busbar_device_unref)
G_DEFINE_BOXED_TYPE(BusbarPort, busbar_port, busbar_port_ref, busbar_port_unref)

/* ── labels ──────────────────────────────────────────────────────────── */

/**
 * busbar_bus_get_label:
 * @bus: a bus
 *
 * Returns: (transfer none): its name for people
 */
const gchar *
busbar_bus_get_label(
	BusbarBus bus
){
	static const gchar * const labels[] =
	{
		"System", "Memory", "USB", "PCIe", "Storage", "Bluetooth", "Display", "Audio", "Network"
	};

	return (guint)bus < G_N_ELEMENTS(labels) ? labels[bus] : "Other";
}

/* One row per BusbarKind, in its order. */
static const struct
{
	const gchar *label;
	const gchar *group;
	const gchar *icon;
} kinds[] =
{
	{ "Unknown", "Unknown", "dialog-question-symbolic" },
	{ "Motherboard", "System", "computer-symbolic" },
	{ "Processor", "System", "computer-symbolic" },
	{ "Firmware", "System", "application-x-firmware-symbolic" },
	{ "Memory", "Memory", "media-flash-symbolic" },
	{ "Drive", "Storage", "drive-harddisk-symbolic" },
	{ "Graphics", "Display", "video-display-symbolic" },
	{ "Display", "Display", "video-display-symbolic" },
	{ "Mouse", "Input", "input-mouse-symbolic" },
	{ "Keyboard", "Input", "input-keyboard-symbolic" },
	{ "Game controller", "Input", "input-gaming-symbolic" },
	{ "Wireless receiver", "Input", "network-wireless-symbolic" },
	{ "Pen", "Input", "input-tablet-symbolic" },
	{ "Microphone", "Audio", "audio-input-microphone-symbolic" },
	{ "Speaker", "Audio", "audio-speakers-symbolic" },
	{ "Headphones", "Audio", "audio-headphones-symbolic" },
	{ "Sound", "Audio", "audio-card-symbolic" },
	{ "Camera", "Camera", "camera-web-symbolic" },
	{ "Network adapter", "Network", "network-wired-symbolic" },
	{ "Bluetooth radio", "Network", "bluetooth-symbolic" },
	{ "Phone", "Other", "phone-symbolic" },
	{ "Printer", "Printer", "printer-symbolic" },
	{ "Hub", "Other", "drive-multidisk-symbolic" },
	{ "Controller", "Other", "application-x-addon-symbolic" },
	{ "Other", "Other", "application-x-addon-symbolic" }
};

/**
 * busbar_kind_get_label:
 * @kind: a kind
 *
 * Returns: (transfer none): its name for people, as "Drive"
 */
const gchar *
busbar_kind_get_label(
	BusbarKind kind
){
	return (guint)kind < G_N_ELEMENTS(kinds) ? kinds[kind].label : kinds[0].label;
}

/**
 * busbar_kind_get_group:
 * @kind: a kind
 *
 * Returns: (transfer none): the group it is listed in, as "Storage"
 */
const gchar *
busbar_kind_get_group(
	BusbarKind kind
){
	return (guint)kind < G_N_ELEMENTS(kinds) ? kinds[kind].group : kinds[0].group;
}

/**
 * busbar_kind_get_icon_name:
 * @kind: a kind
 *
 * Returns: (transfer none): a freedesktop icon name for it
 */
const gchar *
busbar_kind_get_icon_name(
	BusbarKind kind
){
	return (guint)kind < G_N_ELEMENTS(kinds) ? kinds[kind].icon : kinds[0].icon;
}

/**
 * busbar_limit_get_label:
 * @limit: a limit
 *
 * Returns: (transfer none) (nullable): what holds the link back, %NULL
 *   when nothing does
 */
const gchar *
busbar_limit_get_label(
	BusbarLimit limit
){
	switch (limit)
	{
	case BUSBAR_LIMIT_PORT:
		return "the port or slot";
	case BUSBAR_LIMIT_HUB:
		return "a slower hub in between";
	case BUSBAR_LIMIT_CABLE:
		return "probably the cable or an adapter";
	case BUSBAR_LIMIT_UNKNOWN:
		return "not known";
	case BUSBAR_LIMIT_NONE:
	default:
		return NULL;
	}
}

/**
 * busbar_lanes_get_label:
 * @lanes: a source of lanes
 *
 * Returns: (transfer none) (nullable): its name, %NULL when unknown
 */
const gchar *
busbar_lanes_get_label(
	BusbarLanes lanes
){
	return lanes == BUSBAR_LANES_CPU ? "CPU" : lanes == BUSBAR_LANES_CHIPSET ? "Chipset" : NULL;
}

/**
 * busbar_placement_get_label:
 * @placement: a place
 *
 * Returns: (transfer none) (nullable): its name, %NULL when unknown
 */
const gchar *
busbar_placement_get_label(
	BusbarPlacement placement
){
	static const gchar * const labels[] = { NULL, "Back", "Front", "Side", "Internal" };

	return (guint)placement < G_N_ELEMENTS(labels) ? labels[placement] : NULL;
}

/**
 * busbar_health_status_get_label:
 * @status: a verdict
 *
 * Returns: (transfer none): its name
 */
const gchar *
busbar_health_status_get_label(
	BusbarHealthStatus status
){
	static const gchar * const labels[] = { "Not reported", "Good", "Warning", "Failing" };

	return (guint)status < G_N_ELEMENTS(labels) ? labels[status] : labels[0];
}

/* ── facts, links, health ────────────────────────────────────────────── */

static void
fact_free(
	gpointer data
){
	BusbarFact *fact = (BusbarFact *)data;

	g_free(fact->name);
	g_free(fact->value);
	g_free(fact);
}

/**
 * busbar_net_link_new: (skip)
 * @interface: the system's name for the adapter
 *
 * Returns: (transfer full): a link with everything else unknown
 */
BusbarNetLink *
busbar_net_link_new(
	const gchar *interface
){
	BusbarNetLink *self;

	self = g_new0(BusbarNetLink, 1);
	self->interface = g_strdup(interface);
	return self;
}

/**
 * busbar_net_link_free: (skip)
 * @self: (transfer full): a link
 */
void
busbar_net_link_free(
	BusbarNetLink *self
){
	g_free(self->interface);
	g_free(self->band);
	g_free(self->standard);
	g_free(self);
}

/**
 * busbar_health_new: (skip)
 *
 * Returns: (transfer full): a report with nothing known
 */
BusbarHealth *
busbar_health_new(void)
{
	BusbarHealth *self;

	self = g_new0(BusbarHealth, 1);
	self->temperature_c = G_MININT;
	self->wear_percent = -1;
	self->spare_percent = -1;
	self->power_on_hours = -1;
	self->media_errors = -1;
	return self;
}

/**
 * busbar_health_free: (skip)
 * @self: (transfer full): a report
 */
void
busbar_health_free(
	BusbarHealth *self
){
	g_free(self->note);
	g_free(self);
}

/**
 * busbar_net_link_to_string:
 * @self: a link
 *
 * Returns: (transfer full): one line, as "1 Gbps, full duplex"
 */
gchar *
busbar_net_link_to_string(
	const BusbarNetLink *self
){
	g_autoptr(GString) out = g_string_new(NULL);

	if (!self->is_up)
		return g_strdup(self->is_wireless ? "Not connected" : "No cable or no link");
	if (self->mbps > 0)
	{
		g_autofree gchar *speed = busbar_format_mbps(self->mbps);

		g_string_append(out, speed);
	}
	if (self->duplex > 0 && !self->is_wireless)
		g_string_append_printf(out, "%s%s duplex", out->len > 0 ? ", " : "", self->duplex == 2 ? "full" : "half");
	if (self->band != NULL)
		g_string_append_printf(out, "%s%s", out->len > 0 ? ", " : "", self->band);
	if (self->channel > 0)
		g_string_append_printf(out, "%schannel %u", out->len > 0 ? ", " : "", self->channel);
	if (self->signal_dbm != 0)
		g_string_append_printf(out, "%s%d dBm", out->len > 0 ? ", " : "", self->signal_dbm);
	return g_strdup(out->len > 0 ? out->str : "Connected");
}

/* ── devices ─────────────────────────────────────────────────────────── */

/* A prefix and the 32-bit FNV-1a hash of @text, which may hold an address
 * or a serial number and so is never shown or saved itself. */
static gchar *
hash_name(
	const gchar *prefix,
	const gchar *text
){
	guint32 hash = 0x811c9dc5U;
	const guchar *p;

	for (p = (const guchar *)text; *p != 0; p++)
		hash = (hash ^ *p) * 0x01000193U;
	return g_strdup_printf("%s-%08x", prefix, hash);
}

/**
 * busbar_device_get_identity:
 * @self: a device
 *
 * What stays the same when the device moves to another port: made from its
 * serial number when it has one, else its handle.  A name the user gives a
 * device is kept under this.
 *
 * Returns: (transfer full): the identity
 */
gchar *
busbar_device_get_identity(
	const BusbarDevice *self
){
	const gchar *serial = busbar_device_get_fact(self, "Serial number");
	g_autofree gchar *text = NULL;

	if (serial == NULL || self->bus == BUSBAR_BUS_BLUETOOTH)
		return g_strdup(self->handle);
	text = g_strdup_printf("%04x:%04x:%s:%s", self->vendor_id, self->product_id, self->model, serial);
	return hash_name("i", text);
}

/**
 * busbar_port_get_identity:
 * @self: a port
 *
 * Returns: (transfer full): what a place the user gives a port is kept under
 */
gchar *
busbar_port_get_identity(
	const BusbarPort *self
){
	return hash_name("p", self->id);
}

/**
 * busbar_placement_from_name:
 * @name: "back", "front", "side", "internal" or "auto"
 * @placement: (out): the place; %BUSBAR_PLACEMENT_UNKNOWN for "auto"
 *
 * Returns: whether there is such a place
 */
gboolean
busbar_placement_from_name(
	const gchar     *name,
	BusbarPlacement *placement
){
	guint i;

	if (g_ascii_strcasecmp(name, "auto") == 0)
	{
		*placement = BUSBAR_PLACEMENT_UNKNOWN;
		return TRUE;
	}
	for (i = BUSBAR_PLACEMENT_BACK; i <= BUSBAR_PLACEMENT_INTERNAL; i++)
		if (g_ascii_strcasecmp(name, busbar_placement_get_label((BusbarPlacement)i)) == 0)
		{
			*placement = (BusbarPlacement)i;
			return TRUE;
		}
	return FALSE;
}

/**
 * busbar_device_new:
 * @id: a stable id
 * @name: its name
 * @kind: what it is
 * @bus: how it is connected
 *
 * Returns: (transfer full): a device with everything else unknown
 */
BusbarDevice *
busbar_device_new(
	const gchar *id,
	const gchar *name,
	BusbarKind   kind,
	BusbarBus    bus
){
	BusbarDevice *self;

	g_return_val_if_fail(id != NULL && name != NULL, NULL);

	self = g_new0(BusbarDevice, 1);
	self->ref_count = 1;
	self->id = g_strdup(id);
	self->handle = hash_name("d", id);
	self->name = g_strdup(name);
	self->model = g_strdup(name);
	self->kind = kind;
	self->bus = bus;
	self->bus_label = g_strdup(busbar_bus_get_label(bus));
	self->has_driver = TRUE;
	self->is_connected = TRUE;
	self->battery = -1;
	self->facts = g_ptr_array_new_with_free_func(fact_free);
	return self;
}

/**
 * busbar_device_ref:
 * @self: a device
 *
 * Returns: (transfer full): @self
 */
BusbarDevice *
busbar_device_ref(
	BusbarDevice *self
){
	g_atomic_int_inc(&self->ref_count);
	return self;
}

/**
 * busbar_device_unref:
 * @self: (transfer full): a device
 */
void
busbar_device_unref(
	BusbarDevice *self
){
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->handle);
	g_free(self->name);
	g_free(self->model);
	g_free(self->bus_label);
	g_free(self->port);
	g_free(self->parent);
	g_free(self->maker);
	g_free(self->driver);
	g_free(self->slot);
	g_free(self->block);
	g_clear_pointer(&self->net, busbar_net_link_free);
	g_clear_pointer(&self->health, busbar_health_free);
	g_ptr_array_unref(self->facts);
	g_free(self);
}

/**
 * busbar_device_dup:
 * @self: a device
 *
 * A copy that can still be changed: a device in a snapshot cannot.
 *
 * Returns: (transfer full): the copy
 */
BusbarDevice *
busbar_device_dup(
	const BusbarDevice *self
){
	BusbarDevice *copy;
	guint i;

	copy = (BusbarDevice *)g_memdup2(self, sizeof *self);
	copy->ref_count = 1;
	copy->id = g_strdup(self->id);
	copy->handle = g_strdup(self->handle);
	copy->name = g_strdup(self->name);
	copy->model = g_strdup(self->model);
	copy->bus_label = g_strdup(self->bus_label);
	copy->port = g_strdup(self->port);
	copy->parent = g_strdup(self->parent);
	copy->maker = g_strdup(self->maker);
	copy->driver = g_strdup(self->driver);
	copy->slot = g_strdup(self->slot);
	copy->block = g_strdup(self->block);
	if (self->net != NULL)
	{
		copy->net = (BusbarNetLink *)g_memdup2(self->net, sizeof *self->net);
		copy->net->interface = g_strdup(self->net->interface);
		copy->net->band = g_strdup(self->net->band);
		copy->net->standard = g_strdup(self->net->standard);
	}
	if (self->health != NULL)
	{
		copy->health = (BusbarHealth *)g_memdup2(self->health, sizeof *self->health);
		copy->health->note = g_strdup(self->health->note);
	}
	copy->facts = g_ptr_array_new_with_free_func(fact_free);
	for (i = 0; i < self->facts->len; i++)
	{
		const BusbarFact *fact = (const BusbarFact *)g_ptr_array_index(self->facts, i);

		busbar_device_add_fact(copy, fact->name, fact->value, fact->is_private);
	}
	return copy;
}

/**
 * busbar_device_add_fact:
 * @self: a device no snapshot holds yet
 * @name: what it is
 * @value: (nullable): its value; %NULL or an empty one adds nothing
 * @is_private: whether it holds a serial number or an address
 */
void
busbar_device_add_fact(
	BusbarDevice *self,
	const gchar  *name,
	const gchar  *value,
	gboolean      is_private
){
	BusbarFact *fact;

	if (value == NULL || *value == '\0')
		return;
	fact = g_new0(BusbarFact, 1);
	fact->name = g_strdup(name);
	fact->value = g_strdup(value);
	fact->is_private = is_private;
	g_ptr_array_add(self->facts, fact);
}

/**
 * busbar_device_get_fact:
 * @self: a device
 * @name: a fact's name
 *
 * Returns: (transfer none) (nullable): its value
 */
const gchar *
busbar_device_get_fact(
	const BusbarDevice *self,
	const gchar        *name
){
	guint i;

	for (i = 0; i < self->facts->len; i++)
	{
		const BusbarFact *fact = (const BusbarFact *)g_ptr_array_index(self->facts, i);

		if (g_strcmp0(fact->name, name) == 0)
			return fact->value;
	}
	return NULL;
}

/**
 * busbar_device_wifi_has_enough_lanes:
 * @self: a device
 *
 * Whether it is a Wi-Fi card with fewer lanes than it supports, at PCIe
 * 3.0 or newer.  One such lane carries about 7.9 Gbps, more than Wi-Fi
 * delivers, and M.2 Wi-Fi sockets are usually wired with one.
 *
 * Returns: whether its narrow link is normal
 */
gboolean
busbar_device_wifi_has_enough_lanes(
	const BusbarDevice *self
){
	return self->net != NULL && self->net->is_wireless &&
	       self->running.kind == BUSBAR_SPEED_PCIE && self->capable.kind == BUSBAR_SPEED_PCIE &&
	       self->running.value >= 3 && self->running.width >= 1 && self->running.width < self->capable.width;
}

/**
 * busbar_device_is_slow:
 * @self: a device
 *
 * Returns: whether it runs below its own best, beyond normal idling
 */
gboolean
busbar_device_is_slow(
	const BusbarDevice *self
){
	if (self->running.kind == BUSBAR_SPEED_NONE || self->running.kind != self->capable.kind)
		return FALSE;
	if (self->running.kind == BUSBAR_SPEED_PCIE)
		return (self->running.width < self->capable.width && !busbar_device_wifi_has_enough_lanes(self)) ||
		       (!self->idles_down && self->running.value < self->capable.value);
	return busbar_speed_get_mbps(&self->running) < busbar_speed_get_mbps(&self->capable);
}

/**
 * busbar_device_is_integrated_graphics:
 * @self: a device
 *
 * Whether it is graphics built into the processor, which reaches it over
 * an internal link and takes no slot and no lanes.
 *
 * Returns: whether it is
 */
gboolean
busbar_device_is_integrated_graphics(
	const BusbarDevice *self
){
	static const gchar * const marks[] =
	{
		"(tm) graphics", "radeon graphics", "uhd graphics", "hd graphics", "iris", "intel(r) graphics", "vega"
	};
	g_autofree gchar *name = NULL;
	guint i;

	if (self->kind != BUSBAR_KIND_GRAPHICS)
		return FALSE;
	/* on bus 0 it cannot be in a slot, whatever it is called */
	if (g_str_has_prefix(self->id, "pci:0000:00:"))
		return TRUE;
	name = g_ascii_strdown(self->model, -1);
	for (i = 0; i < G_N_ELEMENTS(marks); i++)
		if (strstr(name, marks[i]) != NULL)
			return TRUE;
	return strstr(name, "radeon") != NULL && g_str_has_suffix(name, "m graphics");
}

/* ── ports ───────────────────────────────────────────────────────────── */

/**
 * busbar_port_new:
 * @id: a stable id
 * @name: its name
 * @kind: what it is
 * @bus: its bus
 *
 * Returns: (transfer full): a port with everything else unknown
 */
BusbarPort *
busbar_port_new(
	const gchar    *id,
	const gchar    *name,
	BusbarPortKind  kind,
	BusbarBus       bus
){
	BusbarPort *self;

	g_return_val_if_fail(id != NULL && name != NULL, NULL);

	self = g_new0(BusbarPort, 1);
	self->ref_count = 1;
	self->id = g_strdup(id);
	self->name = g_strdup(name);
	self->kind = kind;
	self->bus = bus;
	return self;
}

/**
 * busbar_port_ref:
 * @self: a port
 *
 * Returns: (transfer full): @self
 */
BusbarPort *
busbar_port_ref(
	BusbarPort *self
){
	g_atomic_int_inc(&self->ref_count);
	return self;
}

/**
 * busbar_port_unref:
 * @self: (transfer full): a port
 */
void
busbar_port_unref(
	BusbarPort *self
){
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->name);
	g_free(self->spec);
	g_free(self->parent);
	g_free(self);
}
