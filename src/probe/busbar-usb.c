/* busbar-usb.c - USB devices and ports from sysfs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * A USB 3 socket is two ports to the kernel, one for USB 2 and one for
 * SuperSpeed.  They are joined here, so a socket is listed once and its
 * speed is the faster of the two.
 */

#include "probe/busbar-part-private.h"

#include <string.h>

#define USB "/sys/bus/usb/devices"

typedef struct
{
	guint class;
	guint sub;
	guint proto;
} Interface;

static gboolean
says(
	const gchar *text,
	const gchar *words
){
	g_auto(GStrv) list = g_strsplit(words, "|", -1);
	guint i;

	for (i = 0; list[i] != NULL; i++)
		if (strstr(text, list[i]) != NULL)
			return TRUE;
	return FALSE;
}

static gboolean
has_class(
	GArray *interfaces,
	guint   class
){
	guint i;

	for (i = 0; i < interfaces->len; i++)
		if (g_array_index(interfaces, Interface, i).class == class)
			return TRUE;
	return FALSE;
}

/* What a USB device is, from its interface classes and its name. */
static BusbarKind
usb_kind(
	GArray      *interfaces,
	guint        device_class,
	const gchar *name
){
	g_autofree gchar *low = g_utf8_strdown(name, -1);
	guint keyboards = 0;
	guint mice = 0;
	gboolean radio = FALSE;
	guint i;

	for (i = 0; i < interfaces->len; i++)
	{
		const Interface *one = &g_array_index(interfaces, Interface, i);

		keyboards += one->class == 0x03 && one->sub == 1 && one->proto == 1;
		mice += one->class == 0x03 && one->sub == 1 && one->proto == 2;
		radio |= one->class == 0xe0 && one->sub == 1 && one->proto == 1;
	}
	if (device_class == 0x09 || has_class(interfaces, 0x09))
		return BUSBAR_KIND_HUB;
	if (radio || says(low, "bluetooth"))
		return BUSBAR_KIND_BLUETOOTH;
	if (has_class(interfaces, 0x08))
		return BUSBAR_KIND_STORAGE;
	if (has_class(interfaces, 0x0e) || has_class(interfaces, 0x10))
		return BUSBAR_KIND_CAMERA;
	if (says(low, "gamepad|joystick|xbox|dualsense|dualshock") || (says(low, "controller") && has_class(interfaces, 0x03)))
		return BUSBAR_KIND_GAMEPAD;
	if (keyboards + mice > 0 && !has_class(interfaces, 0x01))
	{
		if (says(low, "receiver|dongle|unifying|lightspeed"))
			return BUSBAR_KIND_RECEIVER;
		if (says(low, "keyboard"))
			return BUSBAR_KIND_KEYBOARD;
		if (says(low, "mouse|trackball"))
			return BUSBAR_KIND_MOUSE;
		return keyboards >= mice ? BUSBAR_KIND_KEYBOARD : BUSBAR_KIND_MOUSE;
	}
	if (says(low, "tablet|stylus") && has_class(interfaces, 0x03))
		return BUSBAR_KIND_PEN;
	if (has_class(interfaces, 0x01))
	{
		if (says(low, "headset|headphone|bud|airpod|earphone"))
			return BUSBAR_KIND_HEADPHONES;
		return says(low, "mic") ? BUSBAR_KIND_MICROPHONE : BUSBAR_KIND_SPEAKER;
	}
	if (has_class(interfaces, 0x07))
		return BUSBAR_KIND_PRINTER;
	if (has_class(interfaces, 0x06) || says(low, "phone|android"))
		return BUSBAR_KIND_PHONE;
	if (has_class(interfaces, 0x02) || has_class(interfaces, 0x0a) || says(low, "ethernet|wi-fi|wireless adapter"))
		return BUSBAR_KIND_NETWORK;
	return BUSBAR_KIND_OTHER;
}

/* How often an interface's interrupt input is asked, in microseconds. */
static guint
poll_interval(
	BusbarSource *source,
	const gchar  *device,
	const gchar  *interface
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, USB "/%s/%s", device, interface);
	guint best = 0;
	guint i;

	for (i = 0; i < names->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *type = NULL;
		g_autofree gchar *direction = NULL;
		g_autofree gchar *interval = NULL;
		guint value;

		if (!g_str_has_prefix(name, "ep_"))
			continue;
		type = busbar_source_read(source, USB "/%s/%s/%s/type", device, interface, name);
		direction = busbar_source_read(source, USB "/%s/%s/%s/direction", device, interface, name);
		interval = busbar_source_read(source, USB "/%s/%s/%s/interval", device, interface, name);
		if (g_strcmp0(type, "Interrupt") != 0 || g_strcmp0(direction, "in") != 0 || interval == NULL)
			continue;
		value = (guint)g_ascii_strtoull(interval, NULL, 10) * (g_str_has_suffix(interval, "ms") ? 1000 : 1);
		if (value > 0 && (best == 0 || value < best))
			best = value;
	}
	return best;
}

/* "480" -> 480; "1.5" -> 1, as the model stores Low Speed. */
static guint
read_speed(
	BusbarSource *source,
	const gchar  *device
){
	return (guint)busbar_source_read_int(source, 10, 0, USB "/%s/speed", device);
}

/* The device a port folder holds, as "3-5.1"; NULL when it is empty. */
static gchar *
port_device(
	BusbarSource *source,
	const gchar  *path
){
	return busbar_source_link_name(source, "%s/device", path);
}

/* ── ports ───────────────────────────────────────────────────────────── */

typedef struct
{
	gchar    *path;		/* its folder */
	gchar    *hub;		/* "usb3" or "3-5" */
	gchar    *device;	/* what is in it, or NULL */
	gchar    *peer;		/* the folder of its other half, or NULL */
	gchar    *type;		/* connect_type */
	guint     number;
	guint     speed;
	guint     location;
	gboolean  merged;
} RawPort;

static void
raw_port_free(
	gpointer data
){
	RawPort *raw = (RawPort *)data;

	g_free(raw->path);
	g_free(raw->hub);
	g_free(raw->device);
	g_free(raw->peer);
	g_free(raw->type);
	g_free(raw);
}

/* Every port of every hub, the root ones included. */
static GPtrArray *
list_ports(
	BusbarSource *source,
	GPtrArray    *names
){
	GPtrArray *ports = g_ptr_array_new_with_free_func(raw_port_free);
	guint i;

	for (i = 0; i < names->len; i++)
	{
		const gchar *interface = (const gchar *)g_ptr_array_index(names, i);
		const gchar *colon = strchr(interface, ':');
		g_autofree gchar *hub = NULL;
		g_autoptr(GPtrArray) entries = NULL;
		guint k;

		if (colon == NULL || !g_str_has_suffix(interface, ":1.0"))
			continue;
		/* "3-0:1.0" is root hub 3's own interface */
		hub = g_strndup(interface, (gsize)(colon - interface));
		if (g_str_has_suffix(hub, "-0"))
		{
			gchar *root = g_strdup_printf("usb%.*s", (gint)strcspn(hub, "-"), hub);

			g_free(hub);
			hub = root;
		}
		entries = busbar_source_list(source, USB "/%s", interface);
		for (k = 0; k < entries->len; k++)
		{
			const gchar *entry = (const gchar *)g_ptr_array_index(entries, k);
			const gchar *mark = strstr(entry, "-port");
			RawPort *raw;

			if (mark == NULL || !g_ascii_isdigit(mark[5]))
				continue;
			raw = g_new0(RawPort, 1);
			/* resolved, so it can be compared with another port's peer */
			raw->path = busbar_source_resolve(source, USB "/%s/%s", interface, entry);
			if (raw->path == NULL)
			{
				raw_port_free(raw);
				continue;
			}
			raw->hub = g_strdup(hub);
			raw->number = (guint)g_ascii_strtoull(mark + 5, NULL, 10);
			raw->speed = read_speed(source, hub);
			raw->device = port_device(source, raw->path);
			raw->peer = busbar_source_resolve(source, "%s/peer", raw->path);
			raw->type = busbar_source_read(source, "%s/connect_type", raw->path);
			raw->location = (guint)busbar_source_read_int(source, 16, 0, "%s/location", raw->path);
			g_ptr_array_add(ports, raw);
		}
	}
	return ports;
}

/* The other half of a socket: the kernel's own link when there is one,
 * else a root port of another speed that the firmware puts in the same
 * place. */
static RawPort *
find_peer(
	GPtrArray *ports,
	RawPort   *raw
){
	guint i;

	for (i = 0; i < ports->len; i++)
	{
		RawPort *other = (RawPort *)g_ptr_array_index(ports, i);

		if (other == raw || other->merged)
			continue;
		if (raw->peer != NULL ? strcmp(other->path, raw->peer) == 0
		                      : (raw->location != 0 && other->peer == NULL && raw->location == other->location &&
		                         (raw->speed > 480) != (other->speed > 480) && g_strcmp0(raw->type, "hotplug") == 0 &&
		                         g_strcmp0(other->type, "hotplug") == 0))
			return other;
	}
	return NULL;
}

static BusbarPlacement
read_placement(
	BusbarSource *source,
	const RawPort *raw,
	gchar       **side
){
	g_autofree gchar *panel = busbar_source_read(source, "%s/physical_location/panel", raw->path);
	g_autofree gchar *across = busbar_source_read(source, "%s/physical_location/horizontal_position", raw->path);

	if (g_strcmp0(raw->type, "hardwired") == 0)
		return BUSBAR_PLACEMENT_INTERNAL;
	/* "left" and "right" are only believed on a laptop, by the assembler */
	if (g_strcmp0(across, "left") == 0 || g_strcmp0(across, "right") == 0)
		*side = g_steal_pointer(&across);
	if (g_strcmp0(panel, "front") == 0)
		return BUSBAR_PLACEMENT_FRONT;
	if (g_strcmp0(panel, "back") == 0)
		return BUSBAR_PLACEMENT_BACK;
	return BUSBAR_PLACEMENT_UNKNOWN;
}

/* The ports as people see them.  @port_of maps a device to its port and
 * @twins a hub's USB 2 half to its SuperSpeed half and back. */
static void
add_ports(
	BusbarSource *source,
	BusbarPart   *part,
	GPtrArray    *raws,
	GHashTable   *port_of,
	GHashTable   *twins
){
	guint i;

	for (i = 0; i < raws->len; i++)
	{
		RawPort *raw = (RawPort *)g_ptr_array_index(raws, i);
		RawPort *peer;
		RawPort *best;
		g_autoptr(BusbarPort) port = NULL;
		g_autofree gchar *id = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *side = NULL;
		g_autofree gchar *standard = NULL;
		gboolean external = !g_str_has_prefix(raw->hub, "usb");
		gboolean hotplug = g_strcmp0(raw->type, "hotplug") == 0;
		gboolean hardwired = g_strcmp0(raw->type, "hardwired") == 0;

		if (raw->merged)
			continue;
		peer = find_peer(raws, raw);
		if (peer != NULL)
		{
			peer->merged = TRUE;
			if (raw->device != NULL && peer->device != NULL)
			{
				g_hash_table_insert(twins, g_strdup(raw->device), g_strdup(peer->device));
				g_hash_table_insert(twins, g_strdup(peer->device), g_strdup(raw->device));
			}
		}
		/* a root port the firmware does not vouch for is listed only when
		 * something is on it: most are not wired to anything */
		if (raw->device == NULL && (peer == NULL || peer->device == NULL) && !hotplug && (!external || hardwired))
			continue;
		best = peer != NULL && peer->speed > raw->speed ? peer : raw;
		id = g_strdup_printf("usb:%s:%u", best->hub, best->number);
		name = external ? g_strdup_printf("Hub %s port %u", best->hub, best->number)
		                : g_strdup_printf("USB port %s-%u", best->hub + 3, best->number);
		port = busbar_port_new(id, name, hardwired ? BUSBAR_PORT_USB_INTERNAL : BUSBAR_PORT_USB, BUSBAR_BUS_USB);
		busbar_speed_set(&port->capable, BUSBAR_SPEED_USB, best->speed, 0);
		port->placement = read_placement(source, best, &side);
		port->is_free = !hardwired && raw->device == NULL && (peer == NULL || peer->device == NULL);
		port->parent = external ? g_strdup_printf("usb:%s", best->hub) : NULL;
		standard = busbar_speed_get_standard(&port->capable);
		port->spec = side != NULL ? g_strdup_printf("%s, %s", standard, side) : g_strdup(standard);
		if (raw->device != NULL)
			g_hash_table_insert(port_of, g_strdup(raw->device), g_strdup(id));
		if (peer != NULL && peer->device != NULL)
			g_hash_table_insert(port_of, g_strdup(peer->device), g_strdup(id));
		g_ptr_array_add(part->ports, g_steal_pointer(&port));
	}
}

/* ── devices ─────────────────────────────────────────────────────────── */

static BusbarPort *
find_port(
	BusbarPart  *part,
	const gchar *id
){
	guint i;

	for (i = 0; id != NULL && i < part->ports->len; i++)
	{
		BusbarPort *port = (BusbarPort *)g_ptr_array_index(part->ports, i);

		if (strcmp(port->id, id) == 0)
			return port;
	}
	return NULL;
}

static void
add_device(
	BusbarSource *source,
	BusbarPart   *part,
	GPtrArray    *names,
	const gchar  *name,
	const gchar  *ids,
	GHashTable   *port_of,
	GHashTable   *twins
){
	g_autoptr(BusbarDevice) device = NULL;
	g_autoptr(GArray) interfaces = g_array_new(FALSE, TRUE, sizeof(Interface));
	g_autofree gchar *id = g_strconcat("usb:", name, NULL);
	g_autofree gchar *product = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *serial = NULL;
	g_autofree gchar *version = NULL;
	g_autofree gchar *path = NULL;
	g_autofree guint8 *bos = NULL;
	gsize bos_length = 0;
	const gchar *cut;
	BusbarPort *port;
	guint interval = 0;
	guint running = read_speed(source, name);
	guint top;
	guint vendor = (guint)busbar_source_read_int(source, 16, 0, USB "/%s/idVendor", name);
	guint number = (guint)busbar_source_read_int(source, 16, 0, USB "/%s/idProduct", name);
	guint class = (guint)busbar_source_read_int(source, 16, 0, USB "/%s/bDeviceClass", name);
	gboolean undriven = FALSE;
	guint i;

	device = busbar_device_new(id, name, BUSBAR_KIND_OTHER, BUSBAR_BUS_USB);
	/* its interfaces: "3-5.1:1.0" */
	for (i = 0; i < names->len; i++)
	{
		const gchar *entry = (const gchar *)g_ptr_array_index(names, i);
		gsize n = strlen(name);
		g_autofree gchar *driver = NULL;
		Interface one;
		guint every;

		if (strncmp(entry, name, n) != 0 || entry[n] != ':')
			continue;
		one.class = (guint)busbar_source_read_int(source, 16, 0xff, USB "/%s/bInterfaceClass", entry);
		one.sub = (guint)busbar_source_read_int(source, 16, 0, USB "/%s/bInterfaceSubClass", entry);
		one.proto = (guint)busbar_source_read_int(source, 16, 0, USB "/%s/bInterfaceProtocol", entry);
		g_array_append_val(interfaces, one);
		driver = busbar_source_link_name(source, USB "/%s/driver", entry);
		/* a vendor's own class is often driven by a program instead */
		if (driver == NULL && strchr("\x01\x02\x03\x07\x08\x0e\xe0", (gint)one.class) != NULL && one.class != 0)
			undriven = TRUE;
		if (device->driver == NULL)
			device->driver = g_steal_pointer(&driver);
		every = poll_interval(source, name, entry);
		if (every > 0 && (interval == 0 || every < interval))
			interval = every;
	}

	product = busbar_source_read(source, USB "/%s/product", name);
	if (product == NULL && ids != NULL)
		product = busbar_ids_lookup(ids, vendor, number);
	if (product == NULL)
		product = g_strdup_printf("USB device %04x:%04x", vendor, number);
	title = busbar_tidy_name(product);
	g_free(device->name);
	g_free(device->model);
	device->name = g_strdup(title);
	device->model = g_strdup(title);
	device->kind = usb_kind(interfaces, class, title);
	device->vendor_id = vendor;
	device->product_id = number;
	device->has_driver = !undriven;
	device->maker = busbar_source_read(source, USB "/%s/manufacturer", name);
	if (device->maker == NULL && ids != NULL)
		device->maker = busbar_ids_vendor(ids, vendor);
	device->power_ma = (guint)busbar_source_read_int(source, 10, 0, USB "/%s/bMaxPower", name);
	device->is_hidden = device->kind == BUSBAR_KIND_HUB || device->kind == BUSBAR_KIND_BLUETOOTH;
	if (interval > 0 && (device->kind == BUSBAR_KIND_MOUSE || device->kind == BUSBAR_KIND_KEYBOARD ||
	                     device->kind == BUSBAR_KIND_GAMEPAD || device->kind == BUSBAR_KIND_RECEIVER))
		device->polling_hz = 1000000 / interval;

	device->port = g_strdup((const gchar *)g_hash_table_lookup(port_of, name));
	cut = strrchr(name, '.');
	if (cut != NULL)
		device->parent = g_strdup_printf("usb:%.*s", (gint)(cut - name), name);

	/* what it could do, from its own descriptor.  The USB 2 half of a hub
	 * that also came up at SuperSpeed is not slow: its other half is. */
	busbar_speed_set(&device->running, BUSBAR_SPEED_USB, running, 0);
	bos = busbar_source_read_bytes(source, &bos_length, USB "/%s/bos_descriptors", name);
	top = bos != NULL ? busbar_parse_bos(bos, bos_length) : 0;
	if (device->kind == BUSBAR_KIND_HUB && g_hash_table_contains(twins, name))
		top = running;
	busbar_speed_set(&device->capable, BUSBAR_SPEED_USB, MAX(top, running), 0);
	port = find_port(part, device->port);
	if (busbar_device_is_slow(device))
		device->limit = port == NULL ? BUSBAR_LIMIT_UNKNOWN
		              : port->capable.value >= top || port->capable.value > running ? BUSBAR_LIMIT_CABLE
		              : port->parent != NULL ? BUSBAR_LIMIT_HUB : BUSBAR_LIMIT_PORT;
	g_free(device->bus_label);
	device->bus_label = busbar_speed_get_standard(&device->running);
	if (device->bus_label == NULL)
		device->bus_label = g_strdup("USB");

	version = busbar_source_read(source, USB "/%s/version", name);
	busbar_device_add_fact(device, "USB version", version, FALSE);
	serial = busbar_source_read(source, USB "/%s/serial", name);
	busbar_device_add_fact(device, "Serial number", serial, TRUE);

	/* the controller it hangs off, for where its lanes come from */
	path = busbar_source_resolve(source, USB "/%s", name);
	if (path != NULL)
	{
		g_auto(GStrv) steps = g_strsplit(path, "/", -1);

		for (i = 0; steps[i] != NULL && !g_str_has_prefix(steps[i], "usb"); i++)
			;
		if (steps[i] != NULL && i > 0 && strlen(steps[i - 1]) == 12)
			g_hash_table_insert(part->behind, g_strdup(id), g_strdup(steps[i - 1]));
	}
	g_ptr_array_add(part->devices, g_steal_pointer(&device));
}

void
busbar_collect_usb(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, USB);
	g_autoptr(GPtrArray) raws = NULL;
	g_autoptr(GHashTable) port_of = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(GHashTable) twins = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autofree gchar *ids = NULL;
	guint i;

	if (names->len == 0)
		return;
	ids = busbar_source_read(source, "/usr/share/hwdata/usb.ids");
	if (ids == NULL)
		ids = busbar_source_read(source, "/usr/share/misc/usb.ids");
	raws = list_ports(source, names);
	add_ports(source, part, raws, port_of, twins);
	for (i = 0; i < names->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(names, i);

		if (g_ascii_isdigit(*name) && strchr(name, ':') == NULL && busbar_source_exists(source, USB "/%s/idVendor", name))
			add_device(source, part, names, name, ids, port_of, twins);
	}
}
