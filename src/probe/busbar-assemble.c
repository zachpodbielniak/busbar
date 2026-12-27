/* busbar-assemble.c - joins what the collectors found into one snapshot
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * Pure: it reads nothing, so a missing part (a collector that failed or
 * did not answer) only means that its facts are missing.
 */

#include "probe/busbar-part-private.h"

#include <string.h>

/* What every part says together. */
typedef struct
{
	BusbarSnapshot *snapshot;
	GHashTable     *devices;	/* id -> BusbarDevice, not owned */
	GHashTable     *functions;	/* address -> BusbarFunction, not owned */
	GHashTable     *behind;		/* device id -> address, not owned */
} Join;

/* A USB drive is two things to the kernel, a USB device and a disk. */
static gboolean
join_usb_drive(
	Join         *join,
	BusbarDevice *disk
){
	BusbarDevice *usb;
	const gchar *address;
	guint i;

	usb = disk->parent != NULL ? (BusbarDevice *)g_hash_table_lookup(join->devices, disk->parent) : NULL;
	if (usb == NULL)
		return FALSE;
	/* a reader or a dock with several disks keeps the others as they are */
	if (usb->block != NULL)
	{
		disk->bus = BUSBAR_BUS_USB;
		g_free(disk->bus_label);
		disk->bus_label = g_strdup(usb->bus_label);
		disk->port = g_strdup(usb->port);
		disk->running = usb->running;
		disk->capable = usb->capable;
		disk->limit = usb->limit;
		address = (const gchar *)g_hash_table_lookup(join->behind, usb->id);
		if (address != NULL)
			g_hash_table_insert(join->behind, disk->id, (gpointer)address);
		return FALSE;
	}
	usb->kind = BUSBAR_KIND_STORAGE;
	usb->is_removable = TRUE;
	usb->size_bytes = disk->size_bytes;
	usb->block = g_strdup(disk->block);
	usb->health = g_steal_pointer(&disk->health);
	/* the disk's model says more than the bridge chip's name */
	if (g_strcmp0(disk->name, disk->block) != 0)
	{
		g_free(usb->name);
		g_free(usb->model);
		usb->name = disk->maker != NULL && !g_str_has_prefix(disk->name, disk->maker)
		          ? g_strdup_printf("%s %s", disk->maker, disk->name) : g_strdup(disk->name);
		usb->model = g_strdup(usb->name);
	}
	if (g_strcmp0(usb->driver, "uas") == 0 || g_strcmp0(usb->driver, "usb-storage") == 0)
	{
		gchar *label = g_strdup_printf("%s, %s", usb->bus_label, strcmp(usb->driver, "uas") == 0 ? "UASP" : "BOT");

		g_free(usb->bus_label);
		usb->bus_label = label;
	}
	for (i = 0; i < disk->facts->len; i++)
	{
		const BusbarFact *fact = (const BusbarFact *)g_ptr_array_index(disk->facts, i);

		if (busbar_device_get_fact(usb, fact->name) == NULL)
			busbar_device_add_fact(usb, fact->name, fact->value, fact->is_private);
	}
	return TRUE;
}

/* The board's own sound chip on an internal USB link: the board maker's
 * vendor id under a bare name, so that maker's headsets do not count. */
static gboolean
is_onboard_audio(
	const BusbarDevice *device,
	const BusbarBoard  *board
){
	static const struct { const gchar *maker; guint vendor; } makers[] =
	{
		{ "micro-star", 0x0db0 }, { "msi", 0x0db0 }, { "asus", 0x0b05 }, { "gigabyte", 0x0414 }, { "asrock", 0x26ce }
	};
	g_autofree gchar *name = NULL;
	g_autofree gchar *maker = NULL;
	guint i;

	if (device->bus != BUSBAR_BUS_USB || board == NULL || board->maker == NULL ||
	    (device->kind != BUSBAR_KIND_SPEAKER && device->kind != BUSBAR_KIND_MICROPHONE && device->kind != BUSBAR_KIND_HEADPHONES))
		return FALSE;
	name = g_ascii_strdown(device->model, -1);
	if (!g_str_has_prefix(name, "usb audio") && strstr(name, "realtek") == NULL)
		return FALSE;
	maker = g_ascii_strdown(board->maker, -1);
	for (i = 0; i < G_N_ELEMENTS(makers); i++)
		if (strstr(maker, makers[i].maker) != NULL && device->vendor_id == makers[i].vendor)
			return TRUE;
	return FALSE;
}

/* Lighting and cooler controllers sit on internal headers whatever the
 * firmware says about their port. */
static gboolean
is_internal_by_name(
	const BusbarDevice *device
){
	static const gchar * const marks[] =
	{
		"mystic light", "mystique", "aura led", "polychrome", "led controller", "commander", "kraken", "argb"
	};
	g_autofree gchar *name = g_ascii_strdown(device->model, -1);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(marks); i++)
		if (strstr(name, marks[i]) != NULL)
			return TRUE;
	return FALSE;
}

/* A laptop's sockets are on its sides, whatever panel the firmware names;
 * a desktop's sides are not where anybody looks. */
static void
place(
	Join         *join,
	BusbarDevice *device
){
	const BusbarBoard *board = join->snapshot->board;
	BusbarPort *port = busbar_snapshot_get_port(join->snapshot, device->port);

	if (device->placement != BUSBAR_PLACEMENT_UNKNOWN || device->bus == BUSBAR_BUS_BLUETOOTH ||
	    device->bus == BUSBAR_BUS_SYSTEM)
		return;
	if (is_internal_by_name(device) || (device->bus == BUSBAR_BUS_STORAGE && !device->is_removable))
		device->placement = BUSBAR_PLACEMENT_INTERNAL;
	else if (port != NULL)
		device->placement = port->placement;
	if (device->placement == BUSBAR_PLACEMENT_UNKNOWN && device->kind == BUSBAR_KIND_MONITOR)
		device->placement = board != NULL && board->is_portable ? BUSBAR_PLACEMENT_SIDE : BUSBAR_PLACEMENT_BACK;
}

static void
place_port(
	Join       *join,
	BusbarPort *port
){
	const BusbarBoard *board = join->snapshot->board;

	if (port->kind != BUSBAR_PORT_USB || port->parent != NULL || board == NULL)
		return;
	if (board->is_portable)
		port->placement = BUSBAR_PLACEMENT_SIDE;
	else if (port->spec != NULL && strchr(port->spec, ',') != NULL)
		*strchr(port->spec, ',') = '\0';
}

/* The slot the firmware names for a device, only when the device sits
 * right under its root port and just one slot names that port. */
static void
match_slot(
	Join                 *join,
	BusbarDevice         *device,
	const BusbarFunction *function
){
	BusbarBoard *board = join->snapshot->board;
	BusbarSlot *found = NULL;
	guint i;

	for (i = 0; board != NULL && i < board->slots->len; i++)
	{
		BusbarSlot *slot = (BusbarSlot *)g_ptr_array_index(board->slots, i);

		if (g_strcmp0(slot->root, function->root) != 0)
			continue;
		slot->lanes_from = MAX(slot->lanes_from, function->lanes);
		if (found != NULL)
			return;
		found = slot;
	}
	if (found != NULL && function->depth == 1 && function->lanes != BUSBAR_LANES_CHIPSET &&
	    device->bus != BUSBAR_BUS_USB && device->bus != BUSBAR_BUS_DISPLAY)
		device->slot = g_strdup(found->name);
}

static gint
compare_devices(
	gconstpointer a,
	gconstpointer b
){
	const BusbarDevice *x = *(const BusbarDevice * const *)a;
	const BusbarDevice *y = *(const BusbarDevice * const *)b;
	g_autofree gchar *left = NULL;
	g_autofree gchar *right = NULL;
	gint order;

	if (x->bus != y->bus)
		return x->bus < y->bus ? -1 : 1;
	if (x->is_connected != y->is_connected)
		return x->is_connected ? -1 : 1;
	left = g_utf8_casefold(x->name, -1);
	right = g_utf8_casefold(y->name, -1);
	order = g_utf8_collate(left, right);
	return order != 0 ? order : strcmp(x->id, y->id);
}

static gint
compare_ports(
	gconstpointer a,
	gconstpointer b
){
	const BusbarPort *x = *(const BusbarPort * const *)a;
	const BusbarPort *y = *(const BusbarPort * const *)b;

	if (x->bus != y->bus)
		return x->bus < y->bus ? -1 : 1;
	return strcmp(x->id, y->id);
}

static void
join_boards(
	BusbarSnapshot *snapshot,
	BusbarPart     *part
){
	if (part->board == NULL)
		return;
	if (snapshot->board == NULL)
	{
		snapshot->board = g_steal_pointer(&part->board);
		return;
	}
	/* the PCI collector knows only the chipset's link, the other the rest */
	if (busbar_speed_is_known(&part->board->chipset_link))
		snapshot->board->chipset_link = part->board->chipset_link;
	else
	{
		part->board->chipset_link = snapshot->board->chipset_link;
		g_clear_pointer(&snapshot->board, busbar_board_free);
		snapshot->board = g_steal_pointer(&part->board);
	}
}

static void
take_all(
	GPtrArray *to,
	GPtrArray *from
){
	while (from->len > 0)
		g_ptr_array_add(to, g_ptr_array_steal_index(from, 0));
}

/* Joins @parts, which it empties: each is what one collector found. */
BusbarSnapshot *
busbar_assemble(
	GPtrArray *parts
){
	Join join;
	guint i;
	guint k;

	join.snapshot = busbar_snapshot_new();
	join.devices = g_hash_table_new(g_str_hash, g_str_equal);
	join.functions = g_hash_table_new(g_str_hash, g_str_equal);
	join.behind = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < parts->len; i++)
	{
		BusbarPart *part = (BusbarPart *)g_ptr_array_index(parts, i);
		GHashTableIter iter;
		gpointer key;
		gpointer value;

		take_all(join.snapshot->devices, part->devices);
		take_all(join.snapshot->ports, part->ports);
		take_all(join.snapshot->power, part->power);
		take_all(join.snapshot->notes, part->notes);
		join_boards(join.snapshot, part);
		g_hash_table_iter_init(&iter, part->functions);
		while (g_hash_table_iter_next(&iter, &key, &value))
			g_hash_table_insert(join.functions, key, value);
		g_hash_table_iter_init(&iter, part->behind);
		while (g_hash_table_iter_next(&iter, &key, &value))
			g_hash_table_insert(join.behind, key, value);
	}
	for (i = 0; i < join.snapshot->devices->len; i++)
	{
		BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(join.snapshot->devices, i);

		g_hash_table_insert(join.devices, device->id, device);
	}

	/* the parts that describe somebody else's device */
	for (i = 0; i < join.snapshot->devices->len; i++)
	{
		BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(join.snapshot->devices, i);

		if (g_str_has_prefix(device->id, "blk:") && join_usb_drive(&join, device))
		{
			g_hash_table_remove(join.devices, device->id);
			g_hash_table_remove(join.behind, device->id);
			g_ptr_array_remove_index(join.snapshot->devices, i--);
		}
	}
	for (k = 0; k < parts->len; k++)
	{
		BusbarPart *part = (BusbarPart *)g_ptr_array_index(parts, k);

		for (i = 0; i < join.snapshot->devices->len; i++)
		{
			BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(join.snapshot->devices, i);
			gpointer key = NULL;
			gpointer value = NULL;

			if (g_hash_table_steal_extended(part->nets, device->id, &key, &value))
			{
				g_free(key);
				g_clear_pointer(&device->net, busbar_net_link_free);
				device->net = (BusbarNetLink *)value;
				if (device->kind != BUSBAR_KIND_PHONE)
					device->kind = BUSBAR_KIND_NETWORK;
				/* a Wi-Fi card on one lane is not slow after all */
				if (!busbar_device_is_slow(device))
					device->limit = BUSBAR_LIMIT_NONE;
			}
			if (device->block != NULL && g_hash_table_steal_extended(part->health, device->block, &key, &value))
			{
				BusbarHealth *report = (BusbarHealth *)value;

				g_free(key);
				/* the kernel's own sensor is fresher than a cached report */
				if (device->health != NULL && device->health->temperature_c != G_MININT)
					report->temperature_c = device->health->temperature_c;
				g_clear_pointer(&device->health, busbar_health_free);
				device->health = report;
			}
		}
	}

	/* what depends on the board or on the PCI tree */
	for (i = 0; i < join.snapshot->ports->len; i++)
		place_port(&join, (BusbarPort *)g_ptr_array_index(join.snapshot->ports, i));
	for (i = 0; i < join.snapshot->devices->len; i++)
	{
		BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(join.snapshot->devices, i);
		const gchar *address = (const gchar *)g_hash_table_lookup(join.behind, device->id);
		const BusbarFunction *function = address != NULL ? (const BusbarFunction *)g_hash_table_lookup(join.functions, address) : NULL;

		if (is_onboard_audio(device, join.snapshot->board))
		{
			device->kind = BUSBAR_KIND_SOUND;
			device->bus = BUSBAR_BUS_AUDIO;
			device->placement = BUSBAR_PLACEMENT_INTERNAL;
			busbar_device_add_fact(device, "Built in", "The board's sound chip, wired to an internal USB port", FALSE);
		}
		if (function != NULL)
		{
			/* a drive on PCIe has no link of its own: its controller has */
			if (g_str_has_prefix(device->id, "blk:nvme"))
			{
				device->running = function->running;
				device->capable = function->capable;
				device->port = g_strdup(function->port);
				if (busbar_device_is_slow(device))
				{
					BusbarPort *port = busbar_snapshot_get_port(join.snapshot, device->port);

					device->limit = port != NULL && (port->capable.value < device->capable.value || port->capable.width < device->capable.width)
					              ? BUSBAR_LIMIT_PORT : BUSBAR_LIMIT_UNKNOWN;
				}
			}
			device->lanes_from = function->lanes;
			match_slot(&join, device, function);
		}
		if (busbar_device_is_integrated_graphics(device))
		{
			BusbarPort *port = busbar_snapshot_get_port(join.snapshot, device->port);

			device->lanes_from = BUSBAR_LANES_UNKNOWN;
			g_clear_pointer(&device->slot, g_free);
			if (port != NULL)
			{
				g_free(port->name);
				g_free(port->spec);
				port->name = g_strdup("Built into the processor");
				port->spec = g_strdup("Internal link, takes no slot lanes");
			}
		}
		place(&join, device);
	}
	/* "Intel Arc outputs" says more than "Display outputs" on a computer
	 * with two graphics cards */
	for (i = 0; i < join.snapshot->ports->len; i++)
	{
		BusbarPort *port = (BusbarPort *)g_ptr_array_index(join.snapshot->ports, i);
		g_autofree gchar *id = port->kind == BUSBAR_PORT_DISPLAY ? g_strconcat("pci:", port->id + 4, NULL) : NULL;
		BusbarDevice *card = id != NULL ? (BusbarDevice *)g_hash_table_lookup(join.devices, id) : NULL;

		if (card != NULL)
		{
			g_free(port->name);
			port->name = g_strdup_printf("%s outputs", card->name);
		}
	}

	g_ptr_array_sort(join.snapshot->devices, compare_devices);
	g_ptr_array_sort(join.snapshot->ports, compare_ports);
	g_hash_table_unref(join.devices);
	g_hash_table_unref(join.functions);
	g_hash_table_unref(join.behind);
	return join.snapshot;
}
