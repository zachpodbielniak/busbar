/* busbar-power.c - USB-C sockets, USB Power Delivery, batteries, supplies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "probe/busbar-part-private.h"

#include <string.h>

#define TYPEC  "/sys/class/typec"
#define SUPPLY "/sys/class/power_supply"

/* "source [sink]" -> "sink"; a file with one choice has no brackets. */
static gchar *
chosen(
	const gchar *text
){
	const gchar *open = text != NULL ? strchr(text, '[') : NULL;

	if (open == NULL)
		return g_strdup(text);
	return g_strndup(open + 1, strcspn(open + 1, "]"));
}

static gchar *
format_watts(
	guint milliwatts
){
	return milliwatts % 1000 == 0 ? g_strdup_printf("%u W", milliwatts / 1000)
	                              : g_strdup_printf("%.1f W", (gdouble)milliwatts / 1000.0);
}

static gchar *
trim_number(
	gdouble value
){
	gchar text[G_ASCII_DTOSTR_BUF_SIZE];

	return g_strdup(g_ascii_formatd(text, sizeof text, "%.3g", value));
}

/* One list of capabilities, each a folder like "4:fixed_supply" with a
 * voltage and a current in mV and mA.  Returns the most power in it. */
static guint
read_capabilities(
	BusbarSource *source,
	const gchar  *folder,
	const gchar  *current_file,
	GPtrArray    *lines
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, "%s", folder);
	guint best = 0;
	guint i;

	for (i = 0; i < names->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *line = NULL;
		gint64 volts;
		gint64 least;
		gint64 amps;
		gint64 watts;

		if (strchr(name, ':') == NULL)
			continue;
		volts = busbar_source_read_int(source, 10, 0, "%s/%s/voltage", folder, name);
		if (volts == 0)
			volts = busbar_source_read_int(source, 10, 0, "%s/%s/maximum_voltage", folder, name);
		least = busbar_source_read_int(source, 10, 0, "%s/%s/minimum_voltage", folder, name);
		amps = busbar_source_read_int(source, 10, 0, "%s/%s/%s", folder, name, current_file);
		watts = busbar_source_read_int(source, 10, 0, "%s/%s/maximum_power", folder, name);
		if (watts == 0)
			watts = volts * amps / 1000;
		if (volts <= 0 || volts > 60000 || watts <= 0 || watts > 300000)
			continue;
		best = MAX(best, (guint)watts);
		if (lines != NULL)
		{
			g_autofree gchar *v = trim_number((gdouble)volts / 1000.0);
			g_autofree gchar *low = trim_number((gdouble)least / 1000.0);
			g_autofree gchar *a = trim_number((gdouble)amps / 1000.0);
			g_autofree gchar *w = format_watts((guint)watts);

			line = least > 0 ? g_strdup_printf("%s to %s V, %s A (%s)", low, v, a, w)
			                 : g_strdup_printf("%s V, %s A (%s)", v, a, w);
			if (!g_ptr_array_find_with_equal_func(lines, line, g_str_equal, NULL))
				g_ptr_array_add(lines, g_steal_pointer(&line));
		}
	}
	return best;
}

static gchar *
describe_cable(
	BusbarSource *source,
	const gchar  *port
){
	g_autofree gchar *type = NULL;
	g_autofree gchar *plug = NULL;
	GString *out;

	if (!busbar_source_exists(source, TYPEC "/%s-cable", port))
		return NULL;
	type = busbar_source_read(source, TYPEC "/%s-cable/type", port);
	plug = busbar_source_read(source, TYPEC "/%s-cable/plug_type", port);
	out = g_string_new(g_strcmp0(type, "active") == 0 ? "Active cable" : g_strcmp0(type, "passive") == 0 ? "Passive cable" : "Cable");
	if (g_strcmp0(plug, "captive") == 0)
		g_string_append(out, ", fixed to the device");
	return g_string_free_and_steal(out);
}

/* The power supply the USB-C controller registers for a socket, which
 * has the voltage and current that were agreed on. */
static void
read_contract(
	BusbarSource *source,
	GPtrArray    *supplies,
	guint         number,
	BusbarPower  *power
){
	guint i;

	for (i = 0; i < supplies->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(supplies, i);
		const gchar *tail = strrchr(name, ':');

		if (!g_str_has_prefix(name, "ucsi-source-psy") || tail == NULL ||
		    g_ascii_strtoull(tail + 1, NULL, 10) != (guint64)number + 1)
			continue;
		power->millivolts = (guint)(busbar_source_read_int(source, 10, 0, SUPPLY "/%s/voltage_now", name) / 1000);
		power->milliamps = (guint)(busbar_source_read_int(source, 10, 0, SUPPLY "/%s/current_now", name) / 1000);
	}
}

static void
add_socket(
	BusbarSource *source,
	BusbarPart   *part,
	GPtrArray    *supplies,
	const gchar  *port
){
	guint number = (guint)g_ascii_strtoull(port + 4, NULL, 10);
	g_autofree gchar *name = g_strdup_printf("USB-C %u", number + 1);
	g_autofree gchar *power_role = busbar_source_read(source, TYPEC "/%s/power_role", port);
	g_autofree gchar *data_role = busbar_source_read(source, TYPEC "/%s/data_role", port);
	g_autofree gchar *mode = busbar_source_read(source, TYPEC "/%s/power_operation_mode", port);
	BusbarPower *power;

	/* the firmware also says which side a socket is on, but some name one
	 * side for all of them, so that is left out */
	power = busbar_power_new(BUSBAR_POWER_USB_C, name);
	g_ptr_array_add(part->power, power);
	power->is_connected = busbar_source_exists(source, TYPEC "/%s-partner", port);
	if (!power->is_connected)
	{
		power->status = g_strdup("Nothing plugged in");
		return;
	}
	power->power_role = chosen(power_role);
	power->data_role = chosen(data_role);
	power->mode = g_strdup(g_strcmp0(mode, "usb_power_delivery") == 0 ? "USB Power Delivery"
	                     : g_strcmp0(mode, "default") == 0 ? "USB default" : mode);
	power->cable = describe_cable(source, port);
	read_contract(source, supplies, number, power);
	if (g_strcmp0(power->power_role, "sink") == 0)
	{
		g_autofree gchar *theirs = g_strdup_printf(TYPEC "/%s-partner/usb_power_delivery/source-capabilities", port);
		g_autofree gchar *ours = g_strdup_printf(TYPEC "/%s/usb_power_delivery/sink-capabilities", port);

		power->offered_mw = read_capabilities(source, theirs, "maximum_current", power->offers);
		power->wanted_mw = read_capabilities(source, ours, "operational_current", NULL);
		power->status = g_strdup("Powers the computer");
	}
	else
		power->status = g_strdup("The computer powers it");
}

static void
add_battery(
	BusbarSource *source,
	BusbarPart   *part,
	const gchar  *name
){
	BusbarPower *power;
	gint64 now;
	gint64 design;

	power = busbar_power_new(BUSBAR_POWER_BATTERY, "Battery");
	g_ptr_array_add(part->power, power);
	power->is_connected = busbar_source_read_int(source, 10, 1, SUPPLY "/%s/present", name) == 1;
	power->status = busbar_source_read(source, SUPPLY "/%s/status", name);
	power->capacity = (gint)busbar_source_read_int(source, 10, -1, SUPPLY "/%s/capacity", name);
	power->cycles = (gint)busbar_source_read_int(source, 10, -1, SUPPLY "/%s/cycle_count", name);
	power->millivolts = (guint)(busbar_source_read_int(source, 10, 0, SUPPLY "/%s/voltage_now", name) / 1000);
	power->milliamps = (guint)(ABS(busbar_source_read_int(source, 10, 0, SUPPLY "/%s/current_now", name)) / 1000);
	/* in charge or in energy, whichever the battery counts in */
	now = busbar_source_read_int(source, 10, 0, SUPPLY "/%s/charge_full", name);
	design = busbar_source_read_int(source, 10, 0, SUPPLY "/%s/charge_full_design", name);
	if (design <= 0)
	{
		now = busbar_source_read_int(source, 10, 0, SUPPLY "/%s/energy_full", name);
		design = busbar_source_read_int(source, 10, 0, SUPPLY "/%s/energy_full_design", name);
	}
	if (design > 0 && now > 0)
		power->health = (gint)MIN(now * 100 / design, 100);
}

void
busbar_collect_power(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GPtrArray) ports = busbar_source_list(source, TYPEC);
	g_autoptr(GPtrArray) supplies = busbar_source_list(source, SUPPLY);
	guint i;

	for (i = 0; i < ports->len; i++)
	{
		const gchar *port = (const gchar *)g_ptr_array_index(ports, i);

		if (g_str_has_prefix(port, "port") && strchr(port, '-') == NULL && strchr(port, '.') == NULL)
			add_socket(source, part, supplies, port);
	}
	for (i = 0; i < supplies->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(supplies, i);
		g_autofree gchar *type = busbar_source_read(source, SUPPLY "/%s/type", name);
		g_autofree gchar *scope = busbar_source_read(source, SUPPLY "/%s/scope", name);

		/* scope "Device" is a mouse's or a headset's own battery */
		if (g_strcmp0(type, "Battery") == 0 && g_strcmp0(scope, "Device") != 0)
			add_battery(source, part, name);
		else if (g_strcmp0(type, "Mains") == 0)
		{
			BusbarPower *power = busbar_power_new(BUSBAR_POWER_MAINS, "Power supply");

			power->is_connected = busbar_source_read_int(source, 10, 0, SUPPLY "/%s/online", name) == 1;
			power->status = g_strdup(power->is_connected ? "Connected" : "Not connected");
			g_ptr_array_add(part->power, power);
		}
	}
}
