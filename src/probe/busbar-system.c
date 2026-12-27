/* busbar-system.c - the board, the processor, the firmware and the memory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * The firmware table itself is for root only.  udev reads it at boot and
 * keeps the memory part where everybody may read it, and sysfs has the
 * board and BIOS names, so an ordinary user sees everything but the slots.
 */

#include "probe/busbar-part-private.h"

#include <stdio.h>
#include <string.h>

#define DMI "/sys/class/dmi/id"
#define CPU "/sys/devices/system/cpu"

static gchar *
dmi_text(
	BusbarSource *source,
	const gchar  *file
){
	g_autofree gchar *raw = busbar_source_read(source, DMI "/%s", file);

	return busbar_clean_firmware_text(raw);
}

/* The value of the first "key : value" line of /proc/cpuinfo. */
static gchar *
cpuinfo_value(
	const gchar *text,
	const gchar *key
){
	g_auto(GStrv) lines = g_strsplit(text != NULL ? text : "", "\n", 64);
	guint i;

	for (i = 0; lines[i] != NULL; i++)
	{
		gchar *colon = strchr(lines[i], ':');

		if (colon == NULL)
			continue;
		*colon = '\0';
		g_strstrip(lines[i]);
		if (strcmp(lines[i], key) == 0)
			return g_strstrip(g_strndup(colon + 1, strcspn(colon + 1, "\n")));
	}
	return NULL;
}

/* "0-3,8" -> 5. */
static guint
count_list(
	const gchar *list
){
	g_auto(GStrv) parts = g_strsplit(list != NULL ? list : "", ",", -1);
	guint count = 0;
	guint i;

	for (i = 0; parts[i] != NULL && *parts[i] != '\0'; i++)
	{
		gchar *end;
		guint64 from = g_ascii_strtoull(parts[i], &end, 10);
		guint64 to = *end == '-' ? g_ascii_strtoull(end + 1, NULL, 10) : from;

		if (to >= from && to - from < 4096)
			count += (guint)(to - from) + 1;
	}
	return count;
}

static void
add_processor(
	BusbarSource        *source,
	BusbarPart          *part,
	BusbarFirmwareTable *table,
	const gchar         *cpuinfo
){
	g_autoptr(BusbarDevice) device = NULL;
	g_autofree gchar *name = cpuinfo_value(cpuinfo, "model name");
	g_autofree gchar *vendor = cpuinfo_value(cpuinfo, "vendor_id");
	g_autofree gchar *online = busbar_source_read(source, CPU "/online");
	g_autofree gchar *performance = busbar_source_read(source, "/sys/devices/cpu_core/cpus");
	g_autofree gchar *efficient = busbar_source_read(source, "/sys/devices/cpu_atom/cpus");
	g_autofree gchar *cores = NULL;
	g_autoptr(GHashTable) siblings = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	guint threads = count_list(online);
	gint64 most = 0;
	guint i;

	if (name == NULL && table != NULL && table->board != NULL)
		name = g_strdup(table->board->cpu);
	if (name == NULL)
		name = busbar_source_read(source, "/sys/firmware/devicetree/base/model");
	device = busbar_device_new("sys:cpu", name != NULL ? name : "Processor", BUSBAR_KIND_PROCESSOR, BUSBAR_BUS_SYSTEM);
	device->placement = BUSBAR_PLACEMENT_INTERNAL;
	device->maker = g_strdup(g_strcmp0(vendor, "GenuineIntel") == 0 ? "Intel"
	                       : g_strcmp0(vendor, "AuthenticAMD") == 0 ? "AMD" : NULL);
	g_free(device->bus_label);
	device->bus_label = g_strdup("Processor");

	/* threads that share a core list the same siblings */
	for (i = 0; i < threads && i < 4096; i++)
	{
		gchar *list = busbar_source_read(source, CPU "/cpu%u/topology/thread_siblings_list", i);

		if (list != NULL)
			g_hash_table_add(siblings, list);
		most = MAX(most, busbar_source_read_int(source, 10, 0, CPU "/cpu%u/cpufreq/cpuinfo_max_freq", i));
	}
	if (threads > 0)
		cores = g_hash_table_size(siblings) > 0
		      ? g_strdup_printf("%u cores, %u threads", g_hash_table_size(siblings), threads)
		      : g_strdup_printf("%u threads", threads);
	busbar_device_add_fact(device, "Cores", cores, FALSE);
	if (performance != NULL && efficient != NULL)
	{
		g_autofree gchar *split = g_strdup_printf("%u performance, %u efficiency threads",
		                                          count_list(performance), count_list(efficient));

		busbar_device_add_fact(device, "Core types", split, FALSE);
	}
	if (most > 0)
	{
		g_autofree gchar *clock = g_strdup_printf("%.2f GHz", (gdouble)most / 1000000.0);

		busbar_device_add_fact(device, "Fastest clock", clock, FALSE);
	}
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar *size = busbar_source_read(source, CPU "/cpu0/cache/index%u/size", i);
		gint64 level = busbar_source_read_int(source, 10, 0, CPU "/cpu0/cache/index%u/level", i);

		if (level == 3 && size != NULL)
		{
			g_autofree gchar *shown = g_strdup_printf("%" G_GUINT64_FORMAT " MiB", g_ascii_strtoull(size, NULL, 10) / 1024);

			busbar_device_add_fact(device, "Shared cache", shown, FALSE);
		}
	}
	if (table != NULL)
		busbar_device_add_fact(device, "Socket", table->socket, FALSE);
	g_ptr_array_add(part->devices, g_steal_pointer(&device));
}

static void
add_board(
	BusbarSource        *source,
	BusbarPart          *part,
	BusbarFirmwareTable *table,
	const gchar         *cpuinfo
){
	BusbarBoard *board;
	g_autofree gchar *vendor = dmi_text(source, "sys_vendor");
	g_autofree gchar *version = dmi_text(source, "bios_version");
	g_autofree gchar *date = dmi_text(source, "bios_date");
	g_autofree gchar *id = NULL;
	guint month = 0;
	guint day = 0;
	guint year = 0;

	board = table != NULL && table->board != NULL ? g_steal_pointer(&table->board) : busbar_board_new();
	if (board->maker == NULL)
		board->maker = dmi_text(source, "board_vendor");
	if (board->model == NULL)
		board->model = dmi_text(source, "board_name");
	if (board->version == NULL)
		board->version = dmi_text(source, "board_version");
	board->product = dmi_text(source, "product_name");
	if (board->cpu == NULL)
		board->cpu = cpuinfo_value(cpuinfo, "model name");
	if (board->chipset == NULL)
		board->chipset = busbar_chipset_from_model(board->model);
	board->is_portable |= busbar_chassis_is_portable((guint)busbar_source_read_int(source, 10, 0, DMI "/chassis_type"));

	if (board->model != NULL || board->product != NULL)
	{
		g_autoptr(BusbarDevice) device = NULL;
		g_autofree gchar *name = board->is_portable && board->product != NULL
		                       ? g_strjoin(" ", vendor != NULL ? vendor : "", board->product, NULL)
		                       : g_strjoin(" ", board->maker != NULL ? board->maker : "",
		                                   board->model != NULL ? board->model : board->product, NULL);

		device = busbar_device_new("sys:board", g_strstrip(name), BUSBAR_KIND_BOARD, BUSBAR_BUS_SYSTEM);
		g_free(device->bus_label);
		device->bus_label = g_strdup(board->is_portable ? "Laptop" : "Motherboard");
		device->maker = g_strdup(board->maker);
		busbar_device_add_fact(device, "Board", board->model, FALSE);
		busbar_device_add_fact(device, "Revision", board->version, FALSE);
		busbar_device_add_fact(device, "Chipset", board->chipset, FALSE);
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
	}
	if (version != NULL)
	{
		g_autoptr(BusbarDevice) device = NULL;
		g_autofree gchar *maker = dmi_text(source, "bios_vendor");
		g_autofree gchar *name = g_strdup_printf("BIOS %s", version);

		device = busbar_device_new("sys:bios", name, BUSBAR_KIND_FIRMWARE, BUSBAR_BUS_SYSTEM);
		device->maker = g_steal_pointer(&maker);
		g_free(device->bus_label);
		device->bus_label = g_strdup("Firmware");
		busbar_device_add_fact(device, "Version", version, FALSE);
		/* the firmware writes it the American way round */
		if (date != NULL && sscanf(date, "%2u/%2u/%4u", &month, &day, &year) == 3)
			id = g_strdup_printf("%04u-%02u-%02u", year, month, day);
		busbar_device_add_fact(device, "Date", id != NULL ? id : date, FALSE);
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
	}
	part->board = board;
}

static void
add_memory(
	BusbarSource        *source,
	BusbarPart          *part,
	BusbarFirmwareTable *table
){
	g_autoptr(BusbarPort) port = NULL;
	g_autofree gchar *total = NULL;
	guint64 bytes = 0;
	guint i;

	if (table == NULL || table->modules->len == 0)
	{
		g_autofree gchar *info = busbar_source_read(source, "/proc/meminfo");
		const gchar *line = info != NULL ? strstr(info, "MemTotal:") : NULL;
		g_autoptr(BusbarDevice) device = NULL;

		g_ptr_array_add(part->notes, g_strdup("Memory modules are not shown: neither udev nor the firmware table could be read."));
		if (line == NULL)
			return;
		bytes = g_ascii_strtoull(line + 9, NULL, 10) * 1024;
		total = g_strdup_printf("%.0f GiB memory", (gdouble)bytes / (1024.0 * 1024.0 * 1024.0));
		device = busbar_device_new("mem:total", total, BUSBAR_KIND_MEMORY, BUSBAR_BUS_MEMORY);
		device->size_bytes = bytes;
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
		return;
	}
	for (i = 0; i < table->modules->len; i++)
	{
		const BusbarModule *module = (const BusbarModule *)g_ptr_array_index(table->modules, i);
		g_autoptr(BusbarDevice) device = NULL;
		g_autofree gchar *id = g_strdup_printf("mem:%u:%s", i, module->slot != NULL ? module->slot : "");
		g_autofree gchar *size = g_format_size_full(module->bytes, G_FORMAT_SIZE_IEC_UNITS);
		const gchar *type = module->type != NULL ? module->type : "RAM";
		g_autofree gchar *name = NULL;

		bytes += module->bytes;
		/* "64.0 GiB" -> "64 GiB" */
		if (strstr(size, ".0") != NULL)
			memmove(strstr(size, ".0"), strstr(size, ".0") + 2, strlen(strstr(size, ".0") + 2) + 1);
		name = g_strdup_printf("%s%s%s %s", module->maker != NULL ? module->maker : "",
		                       module->maker != NULL ? " " : "", size, type);
		device = busbar_device_new(id, name, BUSBAR_KIND_MEMORY, BUSBAR_BUS_MEMORY);
		device->size_bytes = module->bytes;
		device->maker = g_strdup(module->maker);
		device->slot = g_strdup(module->slot);
		device->port = g_strdup("mem:slots");
		device->placement = BUSBAR_PLACEMENT_INTERNAL;
		g_free(device->bus_label);
		device->bus_label = g_strdup(type);
		/* a kit that runs faster on an XMP or EXPO profile is rated at
		 * what it runs at: the firmware only knows the standard speed */
		busbar_speed_set(&device->running, BUSBAR_SPEED_MEMORY, module->configured, 0);
		busbar_speed_set(&device->capable, BUSBAR_SPEED_MEMORY, MAX(module->rated, module->configured), 0);
		if (busbar_device_is_slow(device))
			device->limit = BUSBAR_LIMIT_UNKNOWN;
		busbar_device_add_fact(device, "Capacity", size, FALSE);
		busbar_device_add_fact(device, "Type", type, FALSE);
		busbar_device_add_fact(device, "Form", module->form, FALSE);
		busbar_device_add_fact(device, "Slot", module->slot, FALSE);
		busbar_device_add_fact(device, "Bank", module->bank, FALSE);
		busbar_device_add_fact(device, "Part number", module->part, FALSE);
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
	}
	port = busbar_port_new("mem:slots", "Memory slots", BUSBAR_PORT_MEMORY, BUSBAR_BUS_MEMORY);
	port->placement = BUSBAR_PLACEMENT_INTERNAL;
	total = g_format_size_full(bytes, G_FORMAT_SIZE_IEC_UNITS);
	port->spec = g_strdup_printf("%u of %u slots filled, %s", table->modules->len, MAX(table->slots, table->modules->len), total);
	g_ptr_array_add(part->ports, g_steal_pointer(&port));
}

void
busbar_collect_system(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(BusbarFirmwareTable) table = NULL;
	g_autofree gchar *cpuinfo = busbar_source_read(source, "/proc/cpuinfo");
	g_autofree guint8 *raw = NULL;
	gsize length = 0;

	raw = busbar_source_read_bytes(source, &length, "/sys/firmware/dmi/tables/DMI");
	if (raw != NULL && length > 0)
		table = busbar_parse_smbios(raw, length);
	else
	{
		g_autofree gchar *text = busbar_source_read(source, "/run/udev/data/+dmi:id");

		if (text != NULL)
			table = busbar_parse_udev_memory(text);
	}
	add_processor(source, part, table, cpuinfo);
	add_memory(source, part, table);
	add_board(source, part, table, cpuinfo);
}
