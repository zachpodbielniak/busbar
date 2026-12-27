/* busbar-pci.c - PCI devices, their links and where their lanes come from
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#include "probe/busbar-part-private.h"

#include <string.h>

#define PCI "/sys/bus/pci/devices"

/* "16.0 GT/s PCIe" -> 4. */
static guint
generation(
	const gchar *text
){
	gdouble gts = text != NULL ? g_ascii_strtod(text, NULL) : 0.0;

	if (gts <= 0.0)
		return 0;
	return gts < 3.0 ? 1 : gts < 6.0 ? 2 : gts < 10.0 ? 3 : gts < 20.0 ? 4 : gts < 40.0 ? 5 : 6;
}

/* @which is "current" or "max".  A function inside the processor has no
 * link and says "Unknown", x0 or x255. */
static void
read_link(
	BusbarSource *source,
	const gchar  *address,
	const gchar  *which,
	BusbarSpeed  *speed
){
	g_autofree gchar *text = busbar_source_read(source, PCI "/%s/%s_link_speed", address, which);
	guint width = (guint)busbar_source_read_int(source, 10, 0, PCI "/%s/%s_link_width", address, which);

	busbar_speed_set(speed, BUSBAR_SPEED_PCIE, width > 0 && width <= 32 ? generation(text) : 0, width);
}

/* AMD's chipsets sit behind a PCIe switch of their own; anything behind
 * one of its ports gets its lanes from the chipset.  The first four are
 * upstream ports (600 and 800 series, X570, 500 series, 400 series). */
static gint
amd_chipset_port(
	guint vendor,
	guint device
){
	static const guint ports[] = { 0x43f4, 0x57ad, 0x43e9, 0x43c6, 0x43f5, 0x57a3, 0x57a4, 0x43ea, 0x43c7 };
	guint i;

	for (i = 0; vendor == 0x1022 && i < G_N_ELEMENTS(ports); i++)
		if (ports[i] == device)
			return (gint)i;
	return -1;
}

/* The PCI addresses in a sysfs path, from bus 0 down to the function. */
static GPtrArray *
path_functions(
	const gchar *path
){
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	g_auto(GStrv) steps = g_strsplit(path, "/", -1);
	guint i;

	for (i = 0; steps[i] != NULL; i++)
		if (strlen(steps[i]) == 12 && steps[i][4] == ':' && steps[i][7] == ':' && steps[i][10] == '.')
			g_ptr_array_add(out, g_strdup(steps[i]));
	return out;
}

static BusbarLanes
lane_source(
	BusbarSource *source,
	GPtrArray    *chain
){
	const gchar *top;
	guint vendor;
	guint number;
	guint i;

	for (i = 0; i < chain->len; i++)
	{
		const gchar *address = (const gchar *)g_ptr_array_index(chain, i);

		if (amd_chipset_port((guint)busbar_source_read_int(source, 16, 0, PCI "/%s/vendor", address),
		                     (guint)busbar_source_read_int(source, 16, 0, PCI "/%s/device", address)) >= 0)
			return BUSBAR_LANES_CHIPSET;
	}
	if (chain->len == 0)
		return BUSBAR_LANES_UNKNOWN;
	top = (const gchar *)g_ptr_array_index(chain, 0);
	vendor = (guint)busbar_source_read_int(source, 16, 0, PCI "/%s/vendor", top);
	number = (guint)g_ascii_strtoull(top + 8, NULL, 16);
	if (vendor == 0x1022)
		return BUSBAR_LANES_CPU;
	/* Intel: the processor's root ports are devices 1 and 6, with 7 and 13
	 * for Thunderbolt and USB; the chipset's are 26 to 29, and its USB,
	 * SATA and audio sit at 20, 23 and 31. */
	if (vendor == 0x8086)
	{
		if (number == 1 || number == 6 || number == 7 || number == 13)
			return BUSBAR_LANES_CPU;
		if (number == 20 || number == 23 || number == 31 || (number >= 26 && number <= 29))
			return BUSBAR_LANES_CHIPSET;
	}
	return BUSBAR_LANES_UNKNOWN;
}

/* What to show a function as.  Bridges are the wiring itself, and an NVMe
 * controller is shown as its drive, so neither is listed. */
static gboolean
pci_kind(
	guint       class,
	BusbarKind *kind,
	BusbarBus  *bus,
	gboolean   *hidden
){
	guint base = class >> 16;
	guint sub = (class >> 8) & 0xff;

	*bus = BUSBAR_BUS_PCIE;
	*hidden = FALSE;
	switch (base)
	{
	case 0x06:
		return FALSE;
	case 0x01:
		*kind = BUSBAR_KIND_CONTROLLER;
		*hidden = TRUE;
		return sub != 0x08;
	case 0x02:
		*kind = BUSBAR_KIND_NETWORK;
		*bus = BUSBAR_BUS_NETWORK;
		return TRUE;
	case 0x03:
		*kind = BUSBAR_KIND_GRAPHICS;
		return TRUE;
	case 0x04:
		*kind = sub == 0x00 ? BUSBAR_KIND_CAMERA : BUSBAR_KIND_SOUND;
		*bus = sub == 0x00 ? BUSBAR_BUS_PCIE : BUSBAR_BUS_AUDIO;
		return TRUE;
	case 0x0d:
		*kind = sub == 0x11 ? BUSBAR_KIND_BLUETOOTH : BUSBAR_KIND_CONTROLLER;
		*hidden = TRUE;
		return TRUE;
	case 0x12:
		*kind = BUSBAR_KIND_OTHER;	/* an accelerator */
		return TRUE;
	default:
		*kind = BUSBAR_KIND_CONTROLLER;
		*hidden = TRUE;
		return TRUE;
	}
}

static void
add_slot(
	BusbarPart     *part,
	const gchar    *bridge,
	BusbarFunction *function,
	BusbarSpeed    *capable
){
	const BusbarSpeed *best = busbar_speed_is_known(capable) ? capable : &function->capable;
	g_autofree gchar *id = g_strconcat("pcie:", bridge, NULL);
	BusbarPort *port;
	guint i;

	function->port = g_strdup(id);
	for (i = 0; i < part->ports->len; i++)
		if (strcmp(((BusbarPort *)g_ptr_array_index(part->ports, i))->id, id) == 0)
			return;
	{
		g_autofree gchar *name = g_strdup_printf("PCIe x%u at %s", best->width, bridge + 5);

		port = busbar_port_new(id, name, BUSBAR_PORT_PCIE, BUSBAR_BUS_PCIE);
	}
	port->capable = *best;
	port->spec = busbar_speed_get_standard(best);
	port->placement = BUSBAR_PLACEMENT_INTERNAL;
	g_ptr_array_add(part->ports, port);
}

void
busbar_collect_pci(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, PCI);
	g_autofree gchar *ids = NULL;
	guint i;

	if (names->len == 0)
		return;
	ids = busbar_source_read(source, "/usr/share/hwdata/pci.ids");
	if (ids == NULL)
		ids = busbar_source_read(source, "/usr/share/misc/pci.ids");
	if (ids == NULL)
		g_ptr_array_add(part->notes, g_strdup("PCI devices are shown by number: the hwdata package is not installed."));

	for (i = 0; i < names->len; i++)
	{
		const gchar *address = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *path = busbar_source_resolve(source, PCI "/%s", address);
		g_autoptr(GPtrArray) chain = NULL;
		g_autoptr(BusbarDevice) device = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *id = NULL;
		g_autofree gchar *shown = NULL;
		BusbarFunction *function;
		BusbarSpeed slot;
		BusbarKind kind;
		BusbarBus bus;
		gboolean hidden;
		guint vendor;
		guint number;
		guint class;

		if (path == NULL || strlen(address) != 12)
			continue;
		vendor = (guint)busbar_source_read_int(source, 16, 0, PCI "/%s/vendor", address);
		number = (guint)busbar_source_read_int(source, 16, 0, PCI "/%s/device", address);
		class = (guint)busbar_source_read_int(source, 16, 0, PCI "/%s/class", address);
		chain = path_functions(path);
		memset(&slot, 0, sizeof slot);

		function = g_new0(BusbarFunction, 1);
		read_link(source, address, "current", &function->running);
		read_link(source, address, "max", &function->capable);
		if (!busbar_speed_is_known(&function->running))
			busbar_speed_set(&function->capable, BUSBAR_SPEED_NONE, 0, 0);
		function->lanes = lane_source(source, chain);
		function->depth = chain->len > 0 ? chain->len - 1 : 0;
		function->root = g_strdup(chain->len > 0 ? (const gchar *)g_ptr_array_index(chain, 0) : address);
		g_hash_table_insert(part->functions, g_strdup(address), function);

		/* the slot is the bridge right above it, with a limit of its own */
		if (chain->len >= 2 && busbar_speed_is_known(&function->running) && class >> 16 != 0x06)
		{
			const gchar *bridge = (const gchar *)g_ptr_array_index(chain, chain->len - 2);

			read_link(source, bridge, "max", &slot);
			add_slot(part, bridge, function, &slot);
		}
		/* the chipset's one link to the processor */
		if (amd_chipset_port(vendor, number) >= 0 && amd_chipset_port(vendor, number) < 4)
		{
			if (part->board == NULL)
				part->board = busbar_board_new();
			part->board->chipset_link = function->running;
			if (!busbar_speed_is_known(&function->running))
				busbar_speed_set(&part->board->chipset_link, BUSBAR_SPEED_PCIE,
				                 amd_chipset_port(vendor, number) < 2 ? 4 : 3, 4);
		}

		if (!pci_kind(class, &kind, &bus, &hidden))
			continue;
		if (ids != NULL)
			name = busbar_ids_lookup(ids, vendor, number);
		if (name == NULL)
			name = g_strdup_printf("PCI device %04x:%04x", vendor, number);
		id = g_strconcat("pci:", address, NULL);
		device = busbar_device_new(id, name, kind, bus);
		device->vendor_id = vendor;
		device->product_id = number;
		device->maker = ids != NULL ? busbar_ids_vendor(ids, vendor) : NULL;
		device->running = function->running;
		device->capable = function->capable;
		device->port = g_strdup(function->port);
		device->is_hidden = hidden;
		/* these lower their link to save power and raise it under load */
		device->idles_down = kind == BUSBAR_KIND_GRAPHICS || kind == BUSBAR_KIND_NETWORK;
		device->driver = busbar_source_link_name(source, PCI "/%s/driver", address);
		device->has_driver = device->driver != NULL || hidden;
		device->placement = BUSBAR_PLACEMENT_INTERNAL;
		g_free(device->bus_label);
		device->bus_label = g_strdup(busbar_speed_is_known(&device->running) ? "PCI Express" : "Built in");
		if (busbar_device_is_slow(device))
			device->limit = busbar_speed_is_known(&slot) &&
			                (slot.value < device->capable.value || slot.width < device->capable.width)
			              ? BUSBAR_LIMIT_PORT : BUSBAR_LIMIT_UNKNOWN;
		busbar_device_add_fact(device, "PCI address", address, FALSE);
		if (kind == BUSBAR_KIND_GRAPHICS)
		{
			gint64 vram = busbar_source_read_int(source, 10, 0, PCI "/%s/mem_info_vram_total", address);

			if (vram > 0)
			{
				shown = g_format_size_full((guint64)vram, G_FORMAT_SIZE_IEC_UNITS);
				busbar_device_add_fact(device, "Video memory", shown, FALSE);
			}
		}
		g_hash_table_insert(part->behind, g_strdup(id), g_strdup(address));
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
	}
}
