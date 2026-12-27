/* busbar-storage.c - drives from sysfs and their health from UDisks2
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * The health report comes from UDisks2, which already reads it as root and
 * shares it with everybody.  busbar never starts a self-test and never
 * asks for more rights.
 */

#include "probe/busbar-part-private.h"

#include <math.h>
#include <string.h>

static const gchar * const not_drives[] = { "loop", "ram", "zram", "dm-", "md", "nbd", "fd", "zd", "bcache", "drbd" };

/* The drive's own temperature sensor, for when UDisks2 is not there. */
static gint
read_temperature(
	BusbarSource *source,
	const gchar  *block
){
	guint i;
	guint k;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(GPtrArray) names = i == 0 ? busbar_source_list(source, "/sys/block/%s/device/hwmon", block)
		                                    : busbar_source_list(source, "/sys/block/%s/device", block);

		for (k = 0; k < names->len; k++)
		{
			const gchar *name = (const gchar *)g_ptr_array_index(names, k);
			gint64 milli;

			if (!g_str_has_prefix(name, "hwmon") || strcmp(name, "hwmon") == 0)
				continue;
			milli = busbar_source_read_int(source, 10, G_MININT64, "/sys/block/%s/device/%s%s/temp1_input",
			                               block, i == 0 ? "hwmon/" : "", name);
			if (milli != G_MININT64)
				return (gint)(milli / 1000);
		}
	}
	return G_MININT;
}

static void
set_sata(
	BusbarSource *source,
	const gchar  *link,
	const gchar  *file,
	BusbarSpeed  *speed
){
	g_autofree gchar *text = busbar_source_read(source, "/sys/class/ata_link/link%s/%s", link, file);
	gdouble gbps = text != NULL ? g_ascii_strtod(text, NULL) : 0.0;

	busbar_speed_set(speed, BUSBAR_SPEED_SATA, gbps <= 0.0 ? 0 : gbps < 2.0 ? 1 : gbps < 4.0 ? 2 : 3, 0);
}

static void
add_sata(
	BusbarSource *source,
	BusbarPart   *part,
	BusbarDevice *device,
	const gchar  *link,
	const gchar  *controller
){
	g_autofree gchar *id = g_strdup_printf("sata:%s", controller != NULL ? controller : link);
	g_autoptr(BusbarPort) port = busbar_port_new(id, "SATA controller", BUSBAR_PORT_SATA, BUSBAR_BUS_STORAGE);
	guint i;

	set_sata(source, link, "sata_spd", &device->running);
	/* the limit is the controller's, not the drive's: an older SATA II
	 * drive on a SATA III port is not slow, and the kernel does not say
	 * what the drive itself could do */
	set_sata(source, link, "hw_sata_spd_limit", &port->capable);
	if (!busbar_speed_is_known(&port->capable))
		busbar_speed_set(&port->capable, BUSBAR_SPEED_SATA, 3, 0);
	port->spec = g_strdup("SATA, AHCI");
	port->placement = BUSBAR_PLACEMENT_INTERNAL;
	g_free(device->bus_label);
	device->bus_label = g_strdup("SATA");
	device->port = g_strdup(id);
	for (i = 0; i < part->ports->len; i++)
		if (strcmp(((BusbarPort *)g_ptr_array_index(part->ports, i))->id, id) == 0)
			return;
	g_ptr_array_add(part->ports, g_steal_pointer(&port));
}

void
busbar_collect_storage(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, "/sys/block");
	guint i;
	guint k;

	for (i = 0; i < names->len; i++)
	{
		const gchar *block = (const gchar *)g_ptr_array_index(names, i);
		g_autoptr(BusbarDevice) device = NULL;
		g_autofree gchar *path = NULL;
		g_autofree gchar *model = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *id = NULL;
		g_autofree gchar *size = NULL;
		g_autofree gchar *serial = NULL;
		g_autofree gchar *controller = NULL;
		g_auto(GStrv) steps = NULL;
		const gchar *pci = NULL;
		const gchar *usb = NULL;
		const gchar *ata = NULL;
		gboolean skip = FALSE;
		gint temperature;

		for (k = 0; k < G_N_ELEMENTS(not_drives); k++)
			skip |= g_str_has_prefix(block, not_drives[k]);
		/* an eMMC's boot areas, and an NVMe controller's further namespaces */
		if (skip || strstr(block, "boot") != NULL || (g_str_has_prefix(block, "nvme") && !g_str_has_suffix(block, "n1")))
			continue;
		path = busbar_source_resolve(source, "/sys/block/%s", block);
		if (path == NULL || strstr(path, "/virtual/") != NULL)
		{
			/* a multipath NVMe drive is virtual, so only its own folder says */
			if (path == NULL || !g_str_has_prefix(block, "nvme"))
				continue;
		}
		steps = g_strsplit(path, "/", -1);
		for (k = 0; steps[k] != NULL; k++)
		{
			const gchar *step = steps[k];

			if (strlen(step) == 12 && step[4] == ':' && step[7] == ':' && step[10] == '.')
				pci = step;
			else if (g_ascii_isdigit(*step) && strchr(step, '-') != NULL && strchr(step, ':') == NULL)
				usb = step;	/* the last one is the drive, those before it hubs */
			else if (g_str_has_prefix(step, "ata") && g_ascii_isdigit(step[3]))
				ata = step + 3;
		}
		/* a multipath drive's own path does not name its controller */
		if (pci == NULL && g_str_has_prefix(block, "nvme"))
			pci = controller = busbar_source_link_name(source, "/sys/class/nvme/%.*s/device",
			                                           (gint)strlen(block) - 2, block);

		model = busbar_source_read(source, "/sys/block/%s/device/model", block);
		if (model == NULL)
			model = busbar_source_read(source, "/sys/block/%s/device/name", block);
		name = busbar_tidy_name(model != NULL ? model : block);
		id = g_strconcat("blk:", block, NULL);
		device = busbar_device_new(id, name, BUSBAR_KIND_STORAGE, BUSBAR_BUS_STORAGE);
		device->block = g_strdup(block);
		device->maker = busbar_source_read(source, "/sys/block/%s/device/vendor", block);
		if (g_strcmp0(device->maker, "ATA") == 0 || (device->maker != NULL && g_str_has_prefix(device->maker, "0x")))
			g_clear_pointer(&device->maker, g_free);
		device->size_bytes = (guint64)busbar_source_read_int(source, 10, 0, "/sys/block/%s/size", block) * 512;
		device->is_removable = busbar_source_read_int(source, 10, 0, "/sys/block/%s/removable", block) == 1 || usb != NULL;
		device->driver = busbar_source_link_name(source, "/sys/block/%s/device/driver", block);
		if (device->size_bytes > 0)
		{
			size = g_format_size(device->size_bytes);
			busbar_device_add_fact(device, "Capacity", size, FALSE);
		}
		else
			busbar_device_add_fact(device, "Media", "None inserted", FALSE);
		if (busbar_source_read_int(source, 10, -1, "/sys/block/%s/queue/rotational", block) == 1 && !g_str_has_prefix(block, "sr"))
			busbar_device_add_fact(device, "Type", "Hard disk", FALSE);
		else if (g_str_has_prefix(block, "nvme"))
			busbar_device_add_fact(device, "Type", "NVMe SSD", FALSE);
		busbar_device_add_fact(device, "Block device", block, FALSE);
		serial = busbar_source_read(source, "/sys/block/%s/device/serial", block);
		busbar_device_add_fact(device, "Serial number", serial, TRUE);

		if (usb != NULL)
			device->parent = g_strconcat("usb:", usb, NULL);	/* the assembler joins the two */
		else if (g_str_has_prefix(block, "nvme"))
		{
			g_free(device->bus_label);
			device->bus_label = g_strdup("NVMe");
		}
		else if (ata != NULL)
			add_sata(source, part, device, ata, pci);
		else if (strstr(path, "/mmc") != NULL)
		{
			g_free(device->bus_label);
			device->bus_label = g_strdup("SD or eMMC");
		}
		if (pci != NULL)
			g_hash_table_insert(part->behind, g_strdup(id), g_strdup(pci));
		temperature = read_temperature(source, block);
		if (temperature != G_MININT)
		{
			device->health = busbar_health_new();
			device->health->temperature_c = temperature;
		}
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
	}
}

/* ── health ──────────────────────────────────────────────────────────── */

/* A number of whichever integer type the service used. */
static gboolean
get_number(
	GVariant    *dict,
	const gchar *key,
	gint64      *out
){
	g_autoptr(GVariant) value = dict != NULL ? g_variant_lookup_value(dict, key, NULL) : NULL;

	if (value == NULL)
		return FALSE;
	switch (g_variant_classify(value))
	{
	case G_VARIANT_CLASS_BYTE:   *out = g_variant_get_byte(value); return TRUE;
	case G_VARIANT_CLASS_UINT16: *out = g_variant_get_uint16(value); return TRUE;
	case G_VARIANT_CLASS_INT32:  *out = g_variant_get_int32(value); return TRUE;
	case G_VARIANT_CLASS_UINT32: *out = g_variant_get_uint32(value); return TRUE;
	case G_VARIANT_CLASS_INT64:  *out = g_variant_get_int64(value); return TRUE;
	case G_VARIANT_CLASS_UINT64: *out = (gint64)MIN(g_variant_get_uint64(value), (guint64)G_MAXINT64); return TRUE;
	case G_VARIANT_CLASS_DOUBLE: *out = (gint64)floor(g_variant_get_double(value)); return TRUE;
	default: return FALSE;
	}
}

static BusbarHealth *
read_nvme(
	BusbarSource    *source,
	GDBusConnection *bus,
	const gchar     *path,
	GVariant        *nvme
){
	BusbarHealth *health;
	g_autoptr(GVariant) warnings = g_variant_lookup_value(nvme, "SmartCriticalWarning", G_VARIANT_TYPE_STRING_ARRAY);
	g_autoptr(GVariant) reply = NULL;
	g_autoptr(GVariant) more = NULL;
	gint64 value;

	if (!get_number(nvme, "SmartUpdated", &value) || value == 0)
		return NULL;
	health = busbar_health_new();
	health->status = BUSBAR_HEALTH_GOOD;
	if (warnings != NULL && g_variant_n_children(warnings) > 0)
	{
		g_autofree const gchar **names = g_variant_get_strv(warnings, NULL);

		/* read-only or unreliable media is a drive that is going */
		health->status = g_strv_contains(names, "degraded") || g_strv_contains(names, "readonly")
		               ? BUSBAR_HEALTH_FAILING : BUSBAR_HEALTH_WARNING;
		health->note = g_strjoinv(", ", (gchar **)names);
	}
	if (get_number(nvme, "SmartTemperature", &value) && value > 0)
		health->temperature_c = (gint)value - 273;
	if (get_number(nvme, "SmartPowerOnHours", &value))
		health->power_on_hours = value;

	reply = g_dbus_connection_call_sync(bus, "org.freedesktop.UDisks2", path, "org.freedesktop.UDisks2.NVMe.Controller",
	                                    "SmartGetAttributes",
	                                    g_variant_new_parsed("({'auth.no_user_interaction': <true>},)"),
	                                    G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 3000, source->cancellable, NULL);
	if (reply != NULL)
		more = g_variant_get_child_value(reply, 0);
	if (get_number(more, "percent_used", &value))
		health->wear_percent = (gint)value;
	if (get_number(more, "avail_spare", &value))
		health->spare_percent = (gint)value;
	if (get_number(more, "media_errors", &value))
		health->media_errors = value;
	return health;
}

static BusbarHealth *
read_ata(
	GVariant *ata
){
	BusbarHealth *health;
	gboolean failing = FALSE;
	gint64 value;

	if (!get_number(ata, "SmartUpdated", &value) || value == 0)
		return NULL;
	health = busbar_health_new();
	g_variant_lookup(ata, "SmartFailing", "b", &failing);
	health->status = failing ? BUSBAR_HEALTH_FAILING : BUSBAR_HEALTH_GOOD;
	if (!failing && get_number(ata, "SmartNumAttributesFailing", &value) && value > 0)
		health->status = BUSBAR_HEALTH_WARNING;
	if (get_number(ata, "SmartTemperature", &value) && value > 0)
		health->temperature_c = (gint)value - 273;
	if (get_number(ata, "SmartPowerOnSeconds", &value) && value > 0)
		health->power_on_hours = value / 3600;
	if (get_number(ata, "SmartNumBadSectors", &value) && value >= 0)
		health->media_errors = value;
	return health;
}

void
busbar_collect_health(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GDBusConnection) bus = NULL;
	g_autoptr(GVariant) reply = NULL;
	g_autoptr(GVariant) objects = NULL;
	g_autoptr(GHashTable) reports = NULL;
	GVariantIter iter;
	const gchar *path;
	GVariant *interfaces;

	if (!source->is_live)
		return;
	bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, source->cancellable, NULL);
	if (bus != NULL)
		reply = g_dbus_connection_call_sync(bus, "org.freedesktop.UDisks2", "/org/freedesktop/UDisks2",
		                                    "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL,
		                                    G_VARIANT_TYPE("(a{oa{sa{sv}}})"), G_DBUS_CALL_FLAGS_NONE, 4000,
		                                    source->cancellable, NULL);
	if (reply == NULL)
	{
		g_ptr_array_add(part->notes, g_strdup("Drive health is not shown: UDisks2 did not answer."));
		return;
	}
	objects = g_variant_get_child_value(reply, 0);
	reports = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)busbar_health_free);

	/* the drives first, then the block devices that point at them */
	g_variant_iter_init(&iter, objects);
	while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces))
	{
		g_autoptr(GVariant) owned = interfaces;
		g_autoptr(GVariant) nvme = g_variant_lookup_value(owned, "org.freedesktop.UDisks2.NVMe.Controller", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) ata = g_variant_lookup_value(owned, "org.freedesktop.UDisks2.Drive.Ata", G_VARIANT_TYPE_VARDICT);
		BusbarHealth *health = nvme != NULL ? read_nvme(source, bus, path, nvme) : ata != NULL ? read_ata(ata) : NULL;

		if (health != NULL)
			g_hash_table_insert(reports, g_strdup(path), health);
	}
	g_variant_iter_init(&iter, objects);
	while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces))
	{
		g_autoptr(GVariant) owned = interfaces;
		g_autoptr(GVariant) block = g_variant_lookup_value(owned, "org.freedesktop.UDisks2.Block", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) partition = g_variant_lookup_value(owned, "org.freedesktop.UDisks2.Partition", NULL);
		const gchar *drive = NULL;
		const gchar *file = NULL;
		gpointer key = NULL;
		gpointer health = NULL;

		if (block == NULL || partition != NULL)
			continue;
		if (!g_variant_lookup(block, "Drive", "&o", &drive) || !g_variant_lookup(block, "Device", "^&ay", &file))
			continue;
		if (g_str_has_prefix(file, "/dev/") && g_hash_table_steal_extended(reports, drive, &key, &health))
		{
			g_free(key);
			g_hash_table_replace(part->health, g_strdup(file + 5), health);
		}
	}
}
