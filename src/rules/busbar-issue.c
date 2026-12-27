/* busbar-issue.c - what is wrong, and what to try
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * Pure rules: a snapshot and the log in, a list out.  An issue is only
 * raised for what was read; a value that is missing raises nothing.
 */

#include "busbar.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(BusbarIssue, busbar_issue, busbar_issue_copy, busbar_issue_free)

/**
 * busbar_issue_copy:
 * @self: an issue
 *
 * Returns: (transfer full): a copy
 */
BusbarIssue *
busbar_issue_copy(
	const BusbarIssue *self
){
	BusbarIssue *copy;

	copy = (BusbarIssue *)g_memdup2(self, sizeof *self);
	copy->device = g_strdup(self->device);
	copy->title = g_strdup(self->title);
	copy->advice = g_strdup(self->advice);
	return copy;
}

/**
 * busbar_issue_free:
 * @self: (transfer full): an issue
 */
void
busbar_issue_free(
	BusbarIssue *self
){
	g_free(self->device);
	g_free(self->title);
	g_free(self->advice);
	g_free(self);
}

/**
 * busbar_severity_get_name:
 * @severity: a severity
 *
 * Returns: (transfer none): "bad", "warning" or "info"
 */
const gchar *
busbar_severity_get_name(
	BusbarSeverity severity
){
	return severity == BUSBAR_SEVERITY_BAD ? "bad" : severity == BUSBAR_SEVERITY_WARNING ? "warning" : "info";
}

/**
 * busbar_issue_kind_get_label:
 * @kind: a kind of issue
 *
 * Returns: (transfer none): its name for people
 */
const gchar *
busbar_issue_kind_get_label(
	BusbarIssueKind kind
){
	static const gchar * const labels[] = { "Dropout", "Driver", "Speed", "Network", "Health", "Power" };

	return (guint)kind < G_N_ELEMENTS(labels) ? labels[kind] : NULL;
}

/* Takes @title. */
static void
add(
	GPtrArray          *out,
	const BusbarDevice *device,
	BusbarIssueKind     kind,
	BusbarSeverity      severity,
	gchar              *title,
	const gchar        *advice
){
	BusbarIssue *issue;

	issue = g_new0(BusbarIssue, 1);
	issue->device = device != NULL ? g_strdup(device->handle) : NULL;
	issue->kind = kind;
	issue->severity = severity;
	issue->title = title;
	issue->advice = g_strdup(advice);
	g_ptr_array_add(out, issue);
}

/* ── one kind of trouble each ────────────────────────────────────────── */

static void
find_dropouts(
	GPtrArray          *out,
	const BusbarDevice *device,
	GPtrArray          *events,
	gint64              since
){
	g_autofree gchar *times = NULL;
	g_autofree gchar *advice = NULL;
	guint count = 0;
	guint seconds = 0;
	guint i;

	for (i = 0; events != NULL && i < events->len; i++)
	{
		const BusbarEvent *event = (const BusbarEvent *)g_ptr_array_index(events, i);

		if (event->kind != BUSBAR_EVENT_DROPOUT || event->at < since || g_strcmp0(event->device, device->handle) != 0)
			continue;
		count++;
		seconds = event->seconds;
	}
	if (count == 0)
		return;
	times = count == 1 ? g_strdup("once") : g_strdup_printf("%u times", count);
	advice = g_strdup_printf("It disappeared %s in the last day and was last back after %u s. The usual causes are a loose "
	                         "cable, a worn port, or a port that cannot supply enough power.", times, seconds);
	add(out, device, BUSBAR_ISSUE_DROPOUT, BUSBAR_SEVERITY_BAD, g_strdup_printf("%s dropped out %s", device->name, times), advice);
}

/* Whether @device is a hub behind another slow hub: one fault, which the
 * first hub's issue already covers. */
static gboolean
is_behind_slow_hub(
	const BusbarSnapshot *snapshot,
	const BusbarDevice   *device
){
	const BusbarPort *port = busbar_snapshot_get_port(snapshot, device->port);
	guint i;

	if (device->kind != BUSBAR_KIND_HUB || port == NULL || port->parent == NULL)
		return FALSE;
	for (i = 0; i < snapshot->devices->len; i++)
	{
		const BusbarDevice *hub = (const BusbarDevice *)g_ptr_array_index(snapshot->devices, i);

		if (g_strcmp0(hub->id, port->parent) == 0)
			return busbar_device_is_slow(hub);
	}
	return FALSE;
}

static void
find_slow_link(
	GPtrArray            *out,
	const BusbarSnapshot *snapshot,
	const BusbarDevice   *device
){
	g_autofree gchar *speeds = NULL;
	g_autofree gchar *built = NULL;
	const gchar *advice;
	BusbarSeverity severity = BUSBAR_SEVERITY_WARNING;

	if (!busbar_device_is_slow(device) || is_behind_slow_hub(snapshot, device))
		return;
	speeds = busbar_speed_compare_string(&device->running, &device->capable);
	switch (device->running.kind)
	{
	case BUSBAR_SPEED_REFRESH:
		advice = built = g_strdup_printf("It can refresh %u times a second at this resolution but is set to %u. Choose the "
		                                 "higher rate in the display settings. Laptops may lower it on battery to save power. If "
		                                 "the higher rate is not offered, the cable or the port is the limit.",
		                                 device->capable.value, device->running.value);
		break;
	case BUSBAR_SPEED_MEMORY:
		if (snapshot->board != NULL && snapshot->board->is_portable)
		{
			severity = BUSBAR_SEVERITY_INFO;
			advice = "The module is rated for more than the computer runs it at. On a laptop the maker and the processor "
			         "set the memory speed, so this is usually normal and there is nothing to change.";
		}
		else
			advice = "Some boards lower the speed with more modules installed. Otherwise check the memory settings in the "
			         "BIOS (XMP or EXPO).";
		break;
	case BUSBAR_SPEED_PCIE:
		advice = device->lanes_from == BUSBAR_LANES_CHIPSET
		       ? "The slot gives it less than the device can use, and it sits behind the chipset, so it also shares the "
		         "chipset's one link to the processor. A slot wired to the processor would do better: the board's manual says "
		         "which ones are."
		       : "The slot gives it less than the device can use. Many boards wire some slots for fewer lanes, or share lanes "
		         "between slots: look in the board's manual for a full-speed one.";
		break;
	case BUSBAR_SPEED_USB:
		if (device->kind == BUSBAR_KIND_HUB && device->limit == BUSBAR_LIMIT_CABLE)
			advice = "The hub came up at USB 2 speed, and so does everything plugged into it. A USB 2 or charging-only cable "
			         "does that. So does a monitor on USB-C that uses all of the cable's fast wires for its picture: look in "
			         "the monitor's menu for a USB 3 or \"high data speed\" setting.";
		else if (device->limit == BUSBAR_LIMIT_HUB)
			advice = "A slower hub sits between it and the computer. Plug it straight into the computer.";
		else if (device->limit == BUSBAR_LIMIT_PORT)
			advice = "The port is the limit. Try a faster one: the ports page lists what each can do.";
		else
			advice = "The port can go faster, so the cable or an adapter is the likely limit. Try another cable.";
		break;
	case BUSBAR_SPEED_SATA:
	case BUSBAR_SPEED_NETWORK:
	case BUSBAR_SPEED_NONE:
	default:
		advice = "Something between it and the computer keeps the link slower than it can go.";
		break;
	}
	add(out, device, BUSBAR_ISSUE_SPEED, severity, g_strdup_printf("%s runs at %s", device->name, speeds), advice);
}

/* The fastest a wired adapter is likely to go when it does not say: every
 * one sold since about 2010 does at least 1 Gbps. */
static guint
expected_mbps(
	const BusbarDevice *device
){
	static const struct { const gchar *mark; guint mbps; } marks[] =
	{
		{ "10gbe", 10000 }, { "10gigabit", 10000 }, { "10gbase", 10000 }, { "x540", 10000 }, { "x550", 10000 },
		{ "aqc107", 10000 }, { "aqc113", 10000 }, { "2.5g", 2500 }, { "5gbe", 5000 }, { "5gigabit", 5000 },
		{ "aqc111", 5000 }, { "i225", 2500 }, { "i226", 2500 }, { "rtl8125", 2500 }, { "rtl8156", 2500 }
	};
	g_autofree gchar *name = NULL;
	g_auto(GStrv) words = NULL;
	guint i;

	if (device->net->max_mbps > 0)
		return device->net->max_mbps;
	words = g_strsplit_set(device->model, " -", -1);
	name = g_strjoinv("", words);
	for (i = 0; name[i] != '\0'; i++)
		name[i] = g_ascii_tolower(name[i]);
	for (i = 0; i < G_N_ELEMENTS(marks); i++)
		if (strstr(name, marks[i].mark) != NULL)
			return marks[i].mbps;
	return 1000;
}

static void
find_network(
	GPtrArray          *out,
	const BusbarDevice *device
){
	const BusbarNetLink *link = device->net;
	guint64 errors;
	guint64 packets;

	if (link == NULL || !link->is_up)
		return;
	if (!link->is_wireless && link->mbps > 0)
	{
		guint best = expected_mbps(device);

		if (link->mbps < best)
		{
			g_autofree gchar *now = busbar_format_mbps(link->mbps);
			g_autofree gchar *could = busbar_format_mbps(best);
			gchar *title = g_strdup_printf("%s links at %s of %s", device->name, now, could);

			/* the other end says what it can do: that settles whose fault */
			if (link->partner_mbps > 0 && link->partner_mbps <= link->mbps)
				add(out, device, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_INFO, title,
				    "The router or switch at the other end offers no more than this, so the link is as fast as it can be. A "
				    "faster port at that end is the only way up.");
			else if (link->mbps >= 1000)
				add(out, device, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_INFO, title,
				    "This is normal if the router or switch only does 1 Gbps. If it is faster too, check the cable: Cat 5e or "
				    "better for 2.5 Gbps, Cat 6 for 5 and 10 Gbps.");
			else
				add(out, device, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_WARNING, title,
				    "The usual causes are a damaged cable or plug, an old or flat cable with only two of its four pairs wired, or "
				    "a switch port that is slower or set to a fixed speed. Try another cable, then another port.");
		}
		if (link->duplex == 1)
			add(out, device, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_WARNING, g_strdup_printf("%s runs at half duplex", device->name),
			    "The link cannot send and receive at once. It happens when one end is set to a fixed speed and the other "
			    "negotiates. Set both to automatic, or replace the cable.");
	}
	/* more than a handful, and more than 1 in 10,000: a few errors right
	 * after plugging in are normal */
	errors = link->rx_errors + link->tx_errors;
	packets = link->rx_packets + link->tx_packets;
	if (errors >= 50 && errors > packets / 10000)
		add(out, device, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_WARNING,
		    g_strdup_printf("%s has %" G_GUINT64_FORMAT " errors on its link", device->name, errors),
		    link->is_wireless
		    ? "Wi-Fi frames are failing: interference, distance or a crowded channel. Moving closer to the access point, or "
		      "moving it to a quieter channel, usually helps."
		    : "Packets arrive damaged. On a wired link that is nearly always the cable, a plug, or the port at the other end: "
		      "try another cable first.");
	if (link->is_wireless && link->signal_dbm < -75)
		add(out, device, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_INFO, g_strdup_printf("%s has a weak Wi-Fi signal", device->name),
		    "A weak signal means lower speeds and dropouts. Move closer to the access point, or away from metal and thick "
		    "walls. For a computer that stays put, a cable is steadier.");
}

static void
find_health(
	GPtrArray          *out,
	const BusbarDevice *device
){
	const BusbarHealth *health = device->health;

	if (health == NULL)
		return;
	if (health->status == BUSBAR_HEALTH_FAILING)
		add(out, device, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_BAD, g_strdup_printf("%s says that it is failing", device->name),
		    "Copy anything you need from it now, then replace it.");
	else if (health->status == BUSBAR_HEALTH_WARNING)
		add(out, device, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_WARNING, g_strdup_printf("%s reports a health warning", device->name),
		    "The drive reports a problem with itself: wear, spare blocks or errors. Make sure that it is backed up, and plan "
		    "to replace it.");
	if (health->wear_percent >= 90)
		add(out, device, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_WARNING,
		    g_strdup_printf("%s has used %d%% of its rated life", device->name, health->wear_percent),
		    "An SSD is rated for a set amount of writing. Many keep working past 100%, but make sure that it is backed up.");
	if (health->temperature_c >= 70)
		add(out, device, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_WARNING,
		    g_strdup_printf("%s runs hot (%d °C)", device->name, health->temperature_c),
		    "A hot drive slows itself down. A heatsink or more airflow over it helps.");
}

static void
find_power(
	GPtrArray         *out,
	const BusbarPower *power
){
	/* a little less than the most it could take makes no difference */
	if (power->kind == BUSBAR_POWER_USB_C && power->offered_mw > 0 && power->offered_mw < power->wanted_mw / 4 * 3)
		add(out, NULL, BUSBAR_ISSUE_POWER, BUSBAR_SEVERITY_INFO,
		    g_strdup_printf("The charger on %s offers %u W, and the computer can take %u W", power->name,
		                    power->offered_mw / 1000, power->wanted_mw / 1000),
		    "It charges, but slowly, and the battery may drain under heavy load. A charger that offers more helps. Above 60 W "
		    "the cable must be rated for 5 A too.");
	if (power->kind == BUSBAR_POWER_BATTERY && power->health >= 0 && power->health < 60)
		add(out, NULL, BUSBAR_ISSUE_POWER, BUSBAR_SEVERITY_INFO,
		    g_strdup_printf("The battery holds %d%% of what it did when new", power->health),
		    "Batteries wear out. A new one brings back the original running time.");
}

static gint
compare_severity(
	gconstpointer a,
	gconstpointer b
){
	const BusbarIssue *x = *(const BusbarIssue * const *)a;
	const BusbarIssue *y = *(const BusbarIssue * const *)b;

	return (gint)x->severity - (gint)y->severity;
}

/**
 * busbar_find_issues:
 * @snapshot: what a scan saw
 * @events: (nullable) (element-type BusbarEvent): the log
 * @since: count dropouts from this time on, in Unix seconds
 *
 * Returns: (transfer full) (element-type BusbarIssue): every issue, worst
 *   first
 */
GPtrArray *
busbar_find_issues(
	const BusbarSnapshot *snapshot,
	GPtrArray            *events,
	gint64                since
){
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_issue_free);
	for (i = 0; i < snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(snapshot->devices, i);

		if (!device->is_connected)
			continue;
		find_dropouts(out, device, events, since);
		if (!device->has_driver)
			add(out, device, BUSBAR_ISSUE_DRIVER, BUSBAR_SEVERITY_BAD, g_strdup_printf("%s has no driver", device->name),
			    "The kernel has nothing that drives it. A newer kernel may, or its maker may offer a module. Searching for its "
			    "vendor and product numbers finds one if there is one.");
		find_slow_link(out, snapshot, device);
		find_network(out, device);
		find_health(out, device);
	}
	for (i = 0; i < snapshot->power->len; i++)
		find_power(out, (const BusbarPower *)g_ptr_array_index(snapshot->power, i));
	g_ptr_array_sort(out, compare_severity);
	return out;
}

/* ── notes ───────────────────────────────────────────────────────────── */

/* The speed written in a kit's part number, as in "F4-3200C16D": four
 * digits on their own that are a speed kits are sold at. */
static guint
speed_from_part(
	const gchar *part
){
	static const guint speeds[] =
	{
		1600, 1866, 2133, 2400, 2666, 2800, 2933, 3000, 3200, 3333, 3466, 3600, 3733, 3800, 3866, 4000, 4133, 4266, 4400,
		4600, 4800, 5200, 5600, 6000, 6200, 6400, 6600, 6800, 7200, 7600, 8000
	};
	const gchar *p = part;
	guint best = 0;
	guint i;

	while (p != NULL && *p != '\0')
	{
		gsize n = strspn(p, "0123456789");

		if (n == 4)
			for (i = 0; i < G_N_ELEMENTS(speeds); i++)
				if (speeds[i] == (guint)g_ascii_strtoull(p, NULL, 10))
					best = MAX(best, speeds[i]);
		p += n > 0 ? n : 1;
	}
	return best;
}

/* Memory at its generation's lowest standard speed.  The firmware cannot
 * see what is printed on the kit, so this says only what is known. */
static gchar *
memory_note(
	const BusbarDevice *device
){
	const gchar *type = busbar_device_get_fact(device, "Type");
	const gchar *part = busbar_device_get_fact(device, "Part number");
	guint base = g_strcmp0(type, "DDR3") == 0 ? 1333 : g_strcmp0(type, "DDR4") == 0 ? 2133 : g_strcmp0(type, "DDR5") == 0 ? 4800 : 0;
	guint rated = speed_from_part(part);

	if (device->running.kind != BUSBAR_SPEED_MEMORY || device->running.value > base || busbar_device_is_slow(device))
		return NULL;
	if (rated > device->running.value)
		return g_strdup_printf("Runs at %u MT/s, the base speed of %s, but its part number (%s) says that it is rated for %u "
		                       "MT/s. Turn on the memory profile in the BIOS (XMP, or EXPO on AMD boards).",
		                       device->running.value, type, part, rated);
	return g_strdup_printf("Runs at %u MT/s, the base speed of %s. Many kits are rated for more: the label says. If yours is, turn "
	                       "on the memory profile in the BIOS (XMP, or EXPO on AMD boards).", device->running.value, type);
}

/**
 * busbar_device_get_notes:
 * @device: a device
 *
 * What looks slow but is normal, or cannot be judged for sure.  Notes are
 * information, never issues.
 *
 * Returns: (transfer full) (element-type utf8): the notes
 */
GPtrArray *
busbar_device_get_notes(
	const BusbarDevice *device
){
	GPtrArray *out;
	gchar *memory;

	out = g_ptr_array_new_with_free_func(g_free);
	if (busbar_device_is_integrated_graphics(device))
		g_ptr_array_add(out, g_strdup("Built into the processor. It takes no slot, and none of the lanes that cards and drives use."));
	if (busbar_device_wifi_has_enough_lanes(device))
		g_ptr_array_add(out, g_strdup_printf("Uses %u of the %u PCIe lanes it supports. Wi-Fi sockets usually have one, and one lane "
		                                     "of PCIe 3.0 carries more than Wi-Fi delivers. Nothing to fix.",
		                                     device->running.width, device->capable.width));
	if (device->idles_down && device->running.kind == BUSBAR_SPEED_PCIE && device->running.value < device->capable.value &&
	    device->running.width >= device->capable.width)
		g_ptr_array_add(out, g_strdup_printf("Runs at PCIe %u.0 now and can go up to %u.0. It lowers its link when there is little to "
		                                     "do, to save power, and raises it under load. Nothing to fix.",
		                                     device->running.value, device->capable.value));
	memory = memory_note(device);
	if (memory != NULL)
		g_ptr_array_add(out, memory);
	return out;
}
