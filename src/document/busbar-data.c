/* busbar-data.c - the pages as data, for scripts and for agents
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * One stable shape.  "schema" goes up only when a field changes its
 * meaning or goes away; new fields may come at any time.  A value that is
 * not known is null, never a guess and never left out.
 */

#include "busbar.h"

#include <json-glib/json-glib.h>
#include <string.h>
#include <yaml-glib.h>

#define SCHEMA 1

typedef struct
{
	const BusbarState       *state;
	const BusbarSnapshot    *snapshot;
	const BusbarPageOptions *options;
	const BusbarQuery       *query;
	JsonBuilder             *json;
} Data;

/* ── small pieces ────────────────────────────────────────────────────── */

static void
put_string(
	Data        *d,
	const gchar *name,
	const gchar *value
){
	json_builder_set_member_name(d->json, name);
	if (value != NULL)
	{
		g_autofree gchar *valid = g_utf8_make_valid(value, -1);

		json_builder_add_string_value(d->json, valid);
	}
	else
		json_builder_add_null_value(d->json);
}

/* Null when @value is what stands for "not reported". */
static void
put_int(
	Data        *d,
	const gchar *name,
	gint64       value,
	gint64       unknown
){
	json_builder_set_member_name(d->json, name);
	if (value != unknown)
		json_builder_add_int_value(d->json, value);
	else
		json_builder_add_null_value(d->json);
}

static void
put_bool(
	Data        *d,
	const gchar *name,
	gboolean     value
){
	json_builder_set_member_name(d->json, name);
	json_builder_add_boolean_value(d->json, value);
}

static void
put_speed(
	Data              *d,
	const gchar       *name,
	const BusbarSpeed *speed
){
	g_autofree gchar *text = busbar_speed_to_string(speed);

	put_string(d, name, text);
}

static void
begin_array(
	Data        *d,
	const gchar *name
){
	json_builder_set_member_name(d->json, name);
	json_builder_begin_array(d->json);
}

static gchar *
iso_time(
	gint64 at
){
	g_autoptr(GDateTime) when = g_date_time_new_from_unix_utc(at);

	return when != NULL ? g_date_time_format_iso8601(when) : NULL;
}

static gchar *
lower(
	const gchar *text
){
	return text != NULL ? g_ascii_strdown(text, -1) : NULL;
}

/* ── things ──────────────────────────────────────────────────────────── */

static void
put_issue(
	Data              *d,
	const BusbarIssue *issue
){
	const BusbarDevice *device = busbar_snapshot_get_device(d->snapshot, issue->device);
	g_autofree gchar *kind = lower(busbar_issue_kind_get_label(issue->kind));

	json_builder_begin_object(d->json);
	put_string(d, "severity", busbar_severity_get_name(issue->severity));
	put_string(d, "kind", kind);
	put_string(d, "device", issue->device);
	put_string(d, "device_name", device != NULL ? device->name : NULL);
	put_string(d, "title", issue->title);
	put_string(d, "advice", issue->advice);
	json_builder_end_object(d->json);
}

/* Every issue the filter keeps, or only those of @only. */
static void
put_issues(
	Data               *d,
	const BusbarDevice *only
){
	guint i;

	begin_array(d, "issues");
	for (i = 0; i < d->state->issues->len; i++)
	{
		const BusbarIssue *issue = (const BusbarIssue *)g_ptr_array_index(d->state->issues, i);
		const BusbarDevice *device = busbar_snapshot_get_device(d->snapshot, issue->device);

		if (only != NULL ? device == only : device != NULL ? busbar_query_matches_device(d->query, d->snapshot, device)
		                                                   : busbar_query_matches_text(d->query, issue->title))
			put_issue(d, issue);
	}
	json_builder_end_array(d->json);
}

static void
put_net(
	Data                *d,
	const BusbarNetLink *net
){
	json_builder_set_member_name(d->json, "link");
	if (net == NULL)
	{
		json_builder_add_null_value(d->json);
		return;
	}
	json_builder_begin_object(d->json);
	put_string(d, "interface", net->interface);
	put_bool(d, "wireless", net->is_wireless);
	put_bool(d, "up", net->is_up);
	put_int(d, "mbps", net->mbps, 0);
	put_int(d, "tx_mbps", net->tx_mbps, 0);
	put_int(d, "max_mbps", net->max_mbps, 0);
	put_int(d, "partner_mbps", net->partner_mbps, 0);
	put_string(d, "duplex", net->duplex == 2 ? "full" : net->duplex == 1 ? "half" : NULL);
	put_int(d, "rx_packets", (gint64)net->rx_packets, -1);
	put_int(d, "tx_packets", (gint64)net->tx_packets, -1);
	put_int(d, "rx_errors", (gint64)net->rx_errors, -1);
	put_int(d, "tx_errors", (gint64)net->tx_errors, -1);
	put_int(d, "signal_dbm", net->signal_dbm, 0);
	put_int(d, "channel", net->channel, 0);
	put_string(d, "band", net->band);
	put_string(d, "standard", net->standard);
	json_builder_end_object(d->json);
}

static void
put_health(
	Data               *d,
	const BusbarHealth *health
){
	g_autofree gchar *status = NULL;

	json_builder_set_member_name(d->json, "health");
	if (health == NULL)
	{
		json_builder_add_null_value(d->json);
		return;
	}
	status = lower(health->status == BUSBAR_HEALTH_UNKNOWN ? NULL : busbar_health_status_get_label(health->status));
	json_builder_begin_object(d->json);
	put_string(d, "status", status);
	put_int(d, "temperature_c", health->temperature_c, G_MININT);
	put_int(d, "life_used_percent", health->wear_percent, -1);
	put_int(d, "spare_percent", health->spare_percent, -1);
	put_int(d, "power_on_hours", health->power_on_hours, -1);
	put_int(d, "unrecovered_errors", health->media_errors, -1);
	put_string(d, "note", health->note);
	json_builder_end_object(d->json);
}

/* What a list needs of a device; @full adds everything else. */
static void
put_device(
	Data               *d,
	const BusbarDevice *device,
	gboolean            full
){
	const BusbarPort *port = busbar_snapshot_get_port(d->snapshot, device->port);
	const BusbarDevice *parent = device->parent != NULL ? busbar_snapshot_get_device(d->snapshot, device->parent) : NULL;
	g_autofree gchar *kind = lower(busbar_kind_get_label(device->kind));
	g_autofree gchar *bus = lower(busbar_bus_get_label(device->bus));
	g_autoptr(GPtrArray) notes = NULL;
	g_autofree gchar *standard = NULL;
	g_autofree gchar *lanes = NULL;
	g_autofree gchar *place = NULL;
	guint i;

	json_builder_begin_object(d->json);
	put_string(d, "id", device->handle);
	put_string(d, "name", device->name);
	put_string(d, "kind", kind);
	put_string(d, "bus", bus);
	put_string(d, "bus_label", device->bus_label);
	put_speed(d, "running", &device->running);
	put_speed(d, "capable", &device->capable);
	put_int(d, "running_mbps", device->running.kind == BUSBAR_SPEED_REFRESH ? 0 : (gint64)busbar_speed_get_mbps(&device->running), 0);
	put_bool(d, "slow", busbar_device_is_slow(device));
	put_bool(d, "connected", device->is_connected);
	put_bool(d, "hidden", device->is_hidden);
	put_string(d, "port", port != NULL ? port->name : NULL);
	put_string(d, "plugged_into", parent != NULL ? parent->handle : NULL);
	if (!full)
	{
		json_builder_end_object(d->json);
		return;
	}
	standard = busbar_speed_get_standard(&device->running);
	lanes = lower(busbar_lanes_get_label(device->lanes_from));
	place = lower(busbar_placement_get_label(device->placement));
	put_string(d, "model", device->model);
	put_string(d, "maker", device->maker);
	put_string(d, "standard", standard);
	put_string(d, "held_back_by", busbar_limit_get_label(device->limit));
	put_speed(d, "port_capable", port != NULL ? &port->capable : &(BusbarSpeed){ BUSBAR_SPEED_NONE, 0, 0 });
	put_string(d, "lanes_from", lanes);
	put_string(d, "slot", device->slot);
	put_string(d, "placement", place);
	put_int(d, "vendor_id", device->vendor_id, 0);
	put_int(d, "product_id", device->vendor_id != 0 ? (gint64)device->product_id : -1, -1);
	put_string(d, "driver", device->driver);
	put_bool(d, "has_driver", device->has_driver);
	put_bool(d, "removable", device->is_removable);
	put_int(d, "size_bytes", (gint64)device->size_bytes, 0);
	put_string(d, "block_device", device->block);
	put_int(d, "battery_percent", device->battery, -1);
	put_int(d, "polling_hz", device->polling_hz, 0);
	put_int(d, "power_ma", device->power_ma, 0);
	put_net(d, device->net);
	put_health(d, device->health);
	json_builder_set_member_name(d->json, "facts");
	json_builder_begin_object(d->json);
	for (i = 0; i < device->facts->len; i++)
	{
		const BusbarFact *fact = (const BusbarFact *)g_ptr_array_index(device->facts, i);

		if (!fact->is_private || d->options->show_ids)
			put_string(d, fact->name, fact->value);
	}
	json_builder_end_object(d->json);
	notes = busbar_device_get_notes(device);
	begin_array(d, "notes");
	for (i = 0; i < notes->len; i++)
		json_builder_add_string_value(d->json, (const gchar *)g_ptr_array_index(notes, i));
	json_builder_end_array(d->json);
	put_issues(d, device);
	json_builder_end_object(d->json);
}

typedef gboolean (*WantFunc)(const BusbarDevice *device);

static void
put_devices(
	Data        *d,
	const gchar *name,
	WantFunc     want,
	gboolean     full
){
	guint i;

	begin_array(d, name);
	for (i = 0; i < d->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(d->snapshot->devices, i);

		if ((want == NULL || want(device)) && (d->options->show_all || !device->is_hidden) &&
		    busbar_query_matches_device(d->query, d->snapshot, device))
			put_device(d, device, full);
	}
	json_builder_end_array(d->json);
}

static gboolean
is_memory(
	const BusbarDevice *device
){
	return device->bus == BUSBAR_BUS_MEMORY;
}

static gboolean
is_drive(
	const BusbarDevice *device
){
	return device->kind == BUSBAR_KIND_STORAGE;
}

static gboolean
has_net(
	const BusbarDevice *device
){
	return device->net != NULL;
}

static gboolean
has_lanes(
	const BusbarDevice *device
){
	return device->running.kind == BUSBAR_SPEED_PCIE;
}

/* ── pages ───────────────────────────────────────────────────────────── */

static void
put_summary(
	Data *d
){
	guint counts[3] = { 0, 0, 0 };
	guint devices = 0;
	guint links = 0;
	guint full = 0;
	guint free_ports = 0;
	guint i;

	for (i = 0; i < d->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(d->snapshot->devices, i);

		if (!device->is_connected || (device->is_hidden && !d->options->show_all) ||
		    !busbar_query_matches_device(d->query, d->snapshot, device))
			continue;
		devices++;
		links += busbar_speed_is_known(&device->running);
		full += busbar_speed_is_known(&device->running) && !busbar_device_is_slow(device);
	}
	for (i = 0; i < d->snapshot->ports->len; i++)
		free_ports += ((const BusbarPort *)g_ptr_array_index(d->snapshot->ports, i))->is_free;
	for (i = 0; i < d->state->issues->len; i++)
		counts[((const BusbarIssue *)g_ptr_array_index(d->state->issues, i))->severity]++;
	put_int(d, "devices", devices, -1);
	put_int(d, "links", links, -1);
	put_int(d, "links_at_full_speed", full, -1);
	put_int(d, "free_usb_ports", free_ports, -1);
	json_builder_set_member_name(d->json, "issue_counts");
	json_builder_begin_object(d->json);
	put_int(d, "bad", counts[0], -1);
	put_int(d, "warning", counts[1], -1);
	put_int(d, "info", counts[2], -1);
	json_builder_end_object(d->json);
	put_issues(d, NULL);
}

static void
put_ports(
	Data *d
){
	guint i;
	guint k;

	begin_array(d, "ports");
	for (i = 0; i < d->snapshot->ports->len; i++)
	{
		const BusbarPort *port = (const BusbarPort *)g_ptr_array_index(d->snapshot->ports, i);
		g_autofree gchar *bus = lower(busbar_bus_get_label(port->bus));
		g_autofree gchar *place = lower(busbar_placement_get_label(port->placement));

		if (!busbar_query_matches_port(d->query, d->snapshot, port))
			continue;
		json_builder_begin_object(d->json);
		put_string(d, "name", port->name);
		put_string(d, "bus", bus);
		put_speed(d, "capable", &port->capable);
		put_bool(d, "free", port->is_free);
		put_string(d, "placement", place);
		put_string(d, "about", port->spec);
		begin_array(d, "devices");
		for (k = 0; k < d->snapshot->devices->len; k++)
		{
			const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(d->snapshot->devices, k);

			if (g_strcmp0(device->port, port->id) != 0)
				continue;
			json_builder_begin_object(d->json);
			put_string(d, "id", device->handle);
			put_string(d, "name", device->name);
			put_speed(d, "running", &device->running);
			json_builder_end_object(d->json);
		}
		json_builder_end_array(d->json);
		json_builder_end_object(d->json);
	}
	json_builder_end_array(d->json);
}

static void
put_board(
	Data *d
){
	const BusbarBoard *board = d->snapshot->board;
	guint i;

	json_builder_set_member_name(d->json, "board");
	if (board == NULL)
		json_builder_add_null_value(d->json);
	else
	{
		json_builder_begin_object(d->json);
		put_string(d, "computer", board->product);
		put_string(d, "model", board->model);
		put_string(d, "maker", board->maker);
		put_string(d, "revision", board->version);
		put_string(d, "processor", board->cpu);
		put_string(d, "chipset", board->chipset);
		put_speed(d, "chipset_link", &board->chipset_link);
		put_bool(d, "portable", board->is_portable);
		begin_array(d, "slots");
		for (i = 0; i < board->slots->len; i++)
		{
			const BusbarSlot *slot = (const BusbarSlot *)g_ptr_array_index(board->slots, i);
			g_autofree gchar *from = lower(busbar_lanes_get_label(slot->lanes_from));

			json_builder_begin_object(d->json);
			put_string(d, "name", slot->name);
			put_string(d, "type", slot->is_m2 ? "m.2" : "pcie");
			put_int(d, "lanes", slot->width, 0);
			put_bool(d, "in_use", slot->in_use);
			put_string(d, "lanes_from", from);
			json_builder_end_object(d->json);
		}
		json_builder_end_array(d->json);
		json_builder_end_object(d->json);
	}
	put_devices(d, "pcie_devices", has_lanes, TRUE);
}

static void
put_power(
	Data *d
){
	static const gchar * const kinds[] = { "usb-c", "battery", "mains" };
	guint i;
	guint k;

	begin_array(d, "power");
	for (i = 0; i < d->snapshot->power->len; i++)
	{
		const BusbarPower *power = (const BusbarPower *)g_ptr_array_index(d->snapshot->power, i);
		g_autofree gchar *hay = g_strjoin(" ", power->name, power->status != NULL ? power->status : "", NULL);

		if (!busbar_query_matches_text(d->query, hay))
			continue;
		json_builder_begin_object(d->json);
		put_string(d, "name", power->name);
		put_string(d, "kind", kinds[power->kind]);
		put_bool(d, "connected", power->is_connected);
		put_string(d, "status", power->status);
		put_string(d, "power_role", power->power_role);
		put_string(d, "data_role", power->data_role);
		put_string(d, "mode", power->mode);
		put_int(d, "millivolts", power->millivolts, 0);
		put_int(d, "milliamps", power->milliamps, 0);
		put_int(d, "offered_mw", power->offered_mw, 0);
		put_int(d, "wanted_mw", power->wanted_mw, 0);
		begin_array(d, "profiles");
		for (k = 0; k < power->offers->len; k++)
			json_builder_add_string_value(d->json, (const gchar *)g_ptr_array_index(power->offers, k));
		json_builder_end_array(d->json);
		put_string(d, "cable", power->cable);
		put_int(d, "charge_percent", power->capacity, -1);
		put_int(d, "health_percent", power->health, -1);
		put_int(d, "cycles", power->cycles, -1);
		json_builder_end_object(d->json);
	}
	json_builder_end_array(d->json);
}

static void
put_log(
	Data *d
){
	guint i;

	begin_array(d, "events");
	for (i = d->state->events->len; i > 0; i--)
	{
		const BusbarEvent *event = (const BusbarEvent *)g_ptr_array_index(d->state->events, i - 1);
		g_autofree gchar *time = iso_time(event->at);
		g_autofree gchar *hay = g_strjoin(" ", event->name, busbar_event_kind_get_label(event->kind),
		                                  event->bus != NULL ? event->bus : "", event->device, NULL);

		if (!busbar_query_matches_text(d->query, hay))
			continue;
		json_builder_begin_object(d->json);
		put_string(d, "time", time);
		put_string(d, "kind", busbar_event_kind_get_name(event->kind));
		put_string(d, "device", event->device);
		put_string(d, "device_name", event->name);
		put_string(d, "bus", event->bus);
		put_string(d, "detail", event->detail);
		put_int(d, "seconds", event->seconds, 0);
		json_builder_end_object(d->json);
	}
	json_builder_end_array(d->json);
}

static void
put_fleet(
	Data *d
){
	guint i;

	begin_array(d, "computers");
	for (i = 0; i < d->state->fleet->len; i++)
	{
		const BusbarMachine *machine = (const BusbarMachine *)g_ptr_array_index(d->state->fleet, i);
		g_autofree gchar *time = machine->taken_at > 0 ? iso_time(machine->taken_at) : NULL;
		g_autofree gchar *hay = g_strjoin(" ", machine->name, machine->worst != NULL ? machine->worst : "", NULL);

		if (!busbar_query_matches_text(d->query, hay))
			continue;
		json_builder_begin_object(d->json);
		put_string(d, "name", machine->name);
		put_string(d, "taken_at", time);
		put_int(d, "devices", machine->devices, -1);
		put_int(d, "links", machine->links, -1);
		put_int(d, "links_at_full_speed", machine->full, -1);
		put_int(d, "bad", machine->bad, -1);
		put_int(d, "warning", machine->warnings, -1);
		put_int(d, "info", machine->notes, -1);
		put_string(d, "worst", machine->worst);
		json_builder_end_object(d->json);
	}
	json_builder_end_array(d->json);
}

/* Every device that matches, hubs included; "plugged_into" makes it a
 * tree. */
static void
put_tree(
	Data *d
){
	guint i;

	begin_array(d, "devices");
	for (i = 0; i < d->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(d->snapshot->devices, i);

		if (busbar_query_matches_device(d->query, d->snapshot, device))
			put_device(d, device, FALSE);
	}
	json_builder_end_array(d->json);
}

static void
put_page(
	Data       *d,
	BusbarPage  page
){
	switch (page)
	{
	case BUSBAR_PAGE_SUMMARY:
		put_summary(d);
		break;
	case BUSBAR_PAGE_DEVICES:
		put_devices(d, "devices", NULL, FALSE);
		break;
	case BUSBAR_PAGE_TREE:
		put_tree(d);
		break;
	case BUSBAR_PAGE_DEVICE:
		json_builder_set_member_name(d->json, "device");
		put_device(d, busbar_snapshot_find_device(d->snapshot, d->options->device, NULL), TRUE);
		break;
	case BUSBAR_PAGE_PORTS:
		put_ports(d);
		break;
	case BUSBAR_PAGE_BOARD:
		put_board(d);
		break;
	case BUSBAR_PAGE_MEMORY:
		put_devices(d, "modules", is_memory, TRUE);
		break;
	case BUSBAR_PAGE_POWER:
		put_power(d);
		break;
	case BUSBAR_PAGE_NETWORK:
		put_devices(d, "adapters", has_net, TRUE);
		break;
	case BUSBAR_PAGE_STORAGE:
		put_devices(d, "drives", is_drive, TRUE);
		break;
	case BUSBAR_PAGE_ISSUES:
		put_issues(d, NULL);
		break;
	case BUSBAR_PAGE_LOG:
		put_log(d);
		break;
	case BUSBAR_PAGE_FLEET:
		put_fleet(d);
		break;
	case BUSBAR_N_PAGES:
	default:
		break;
	}
}

/* ── writing ─────────────────────────────────────────────────────────── */

static void
data_begin(
	Data                    *d,
	const BusbarState       *state,
	const BusbarPageOptions *options,
	BusbarQuery             *query
){
	g_autofree gchar *time = iso_time(state->snapshot->taken_at);
	guint i;

	d->state = state;
	d->snapshot = state->snapshot;
	d->options = options;
	d->query = query;
	d->json = json_builder_new();
	json_builder_begin_object(d->json);
	put_int(d, "schema", SCHEMA, -1);
	put_string(d, "busbar", busbar_get_version_string());
	put_string(d, "taken_at", time);
	put_string(d, "host", state->snapshot->host);
	begin_array(d, "scan_notes");
	for (i = 0; i < state->snapshot->notes->len; i++)
		json_builder_add_string_value(d->json, (const gchar *)g_ptr_array_index(state->snapshot->notes, i));
	json_builder_end_array(d->json);
}

static gchar *
data_end(
	Data     *d,
	gboolean  yaml
){
	g_autoptr(JsonBuilder) json = d->json;
	g_autoptr(JsonNode) root = NULL;
	g_autoptr(JsonGenerator) generator = NULL;
	g_autofree gchar *text = NULL;

	json_builder_end_object(json);
	root = json_builder_get_root(json);
	if (yaml)
	{
		g_autoptr(YamlNode) node = yaml_node_from_json_node(root);
		g_autoptr(YamlGenerator) writer = yaml_generator_new();
		g_autoptr(GError) error = NULL;

		yaml_generator_set_root(writer, node);
		text = yaml_generator_to_data(writer, NULL, &error);
		if (text == NULL)
			g_warning("The data could not be written as YAML: %s", error->message);
		return g_steal_pointer(&text);
	}
	generator = json_generator_new();
	json_generator_set_root(generator, root);
	json_generator_set_pretty(generator, TRUE);
	text = json_generator_to_data(generator, NULL);
	return g_strconcat(text, "\n", NULL);
}

static const BusbarPageOptions no_options;

/**
 * busbar_page_to_data:
 * @page: which page
 * @state: what to build it from
 * @options: (nullable): what to put in it
 * @yaml: YAML rather than JSON
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the page as data; %NULL only for
 *   %BUSBAR_PAGE_DEVICE when no single device matches
 */
gchar *
busbar_page_to_data(
	BusbarPage                page,
	const BusbarState        *state,
	const BusbarPageOptions  *options,
	gboolean                  yaml,
	GError                  **error
){
	g_autoptr(BusbarQuery) query = NULL;
	Data d;

	g_return_val_if_fail((guint)page < BUSBAR_N_PAGES, NULL);

	if (options == NULL)
		options = &no_options;
	if (page == BUSBAR_PAGE_DEVICE &&
	    busbar_snapshot_find_device(state->snapshot, options->device != NULL ? options->device : "", error) == NULL)
		return NULL;
	query = busbar_query_new(options->filter);
	data_begin(&d, state, options, query);
	put_page(&d, page);
	return data_end(&d, yaml);
}

/**
 * busbar_report_to_data:
 * @state: what to build it from
 * @options: (nullable): what to put in it
 * @yaml: YAML rather than JSON
 *
 * Returns: (transfer full): every page as data, each under its name
 */
gchar *
busbar_report_to_data(
	const BusbarState       *state,
	const BusbarPageOptions *options,
	gboolean                 yaml
){
	g_autoptr(BusbarQuery) query = NULL;
	Data d;
	guint i;

	if (options == NULL)
		options = &no_options;
	query = busbar_query_new(options->filter);
	data_begin(&d, state, options, query);
	for (i = 0; i < BUSBAR_N_PAGES; i++)
	{
		if (i == BUSBAR_PAGE_DEVICE || i == BUSBAR_PAGE_ISSUES)
			continue;
		json_builder_set_member_name(d.json, busbar_page_get_name((BusbarPage)i));
		json_builder_begin_object(d.json);
		put_page(&d, (BusbarPage)i);
		json_builder_end_object(d.json);
	}
	return data_end(&d, yaml);
}
