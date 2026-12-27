/* busbar-page.c - builds the pages every client has
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Pure: a state in, a document out.  What a page shows is decided here
 * and nowhere else.
 */

#include "busbar.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(BusbarState, busbar_state, busbar_state_ref, busbar_state_unref)

#define DAY_SECONDS (24 * 60 * 60)

/* A page's parts, shared by its builder's helpers. */
typedef struct
{
	const BusbarState       *state;
	const BusbarSnapshot    *snapshot;
	const BusbarPageOptions *options;
	const BusbarQuery       *query;
	BusbarDocument          *doc;
} Build;

typedef void (*BuildFunc)(Build *b);

/* ── the state ───────────────────────────────────────────────────────── */

/**
 * busbar_state_new:
 * @snapshot: what a scan saw
 * @events: (nullable) (element-type BusbarEvent): the log, oldest first
 * @fleet: (nullable) (element-type BusbarMachine): the other computers
 *
 * Returns: (transfer full): all of it, with the issues found in them
 */
BusbarState *
busbar_state_new(
	BusbarSnapshot *snapshot,
	GPtrArray      *events,
	GPtrArray      *fleet
){
	BusbarState *self;

	self = g_new0(BusbarState, 1);
	self->ref_count = 1;
	self->snapshot = busbar_snapshot_ref(snapshot);
	self->events = events != NULL ? g_ptr_array_ref(events)
	                              : g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	self->fleet = fleet != NULL ? g_ptr_array_ref(fleet)
	                            : g_ptr_array_new_with_free_func((GDestroyNotify)busbar_machine_free);
	self->issues = busbar_find_issues(snapshot, self->events, snapshot->taken_at - DAY_SECONDS);
	return self;
}

/**
 * busbar_state_ref:
 * @self: a state
 *
 * Returns: (transfer full): @self
 */
BusbarState *
busbar_state_ref(
	BusbarState *self
){
	g_atomic_int_inc(&self->ref_count);
	return self;
}

/**
 * busbar_state_unref:
 * @self: (transfer full): a state
 */
void
busbar_state_unref(
	BusbarState *self
){
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	busbar_snapshot_unref(self->snapshot);
	g_ptr_array_unref(self->events);
	g_ptr_array_unref(self->fleet);
	g_ptr_array_unref(self->issues);
	g_free(self);
}

/* ── pieces ──────────────────────────────────────────────────────────── */

static BusbarTone
severity_tone(
	BusbarSeverity severity
){
	return severity == BUSBAR_SEVERITY_BAD ? BUSBAR_TONE_BAD
	     : severity == BUSBAR_SEVERITY_WARNING ? BUSBAR_TONE_WARNING : BUSBAR_TONE_ACCENT;
}

/* Whether a device is on a list at all. */
static gboolean
is_listed(
	Build              *b,
	const BusbarDevice *device
){
	return (b->options->show_all || !device->is_hidden) && busbar_query_matches_device(b->query, b->snapshot, device);
}

static void
add_fact(
	BusbarBlock *facts,
	const gchar *name,
	const gchar *value,
	BusbarTone   tone
){
	BusbarRow *row;

	if (value == NULL || *value == '\0')
		return;
	row = busbar_block_add_row(facts, NULL);
	busbar_row_add_cell(row, name, BUSBAR_TONE_DIM);
	busbar_row_add_cell(row, value, tone);
}

/* Takes @value. */
static void
take_fact(
	BusbarBlock *facts,
	const gchar *name,
	gchar       *value,
	BusbarTone   tone
){
	add_fact(facts, name, value, tone);
	g_free(value);
}

static void
add_tile(
	BusbarBlock *tiles,
	guint        count,
	const gchar *one,
	const gchar *many,
	BusbarTone   tone
){
	g_autofree gchar *number = g_strdup_printf("%u", count);
	BusbarRow *row = busbar_block_add_row(tiles, NULL);

	busbar_row_add_cell(row, number, count > 0 ? tone : BUSBAR_TONE_NORMAL);
	busbar_row_add_cell(row, count == 1 ? one : many, BUSBAR_TONE_NORMAL);
}

/* The speed a device runs at, coloured by how it compares, with a bar. */
static void
add_speed_cell(
	BusbarRow          *row,
	const BusbarDevice *device
){
	g_autofree gchar *text = busbar_speed_to_string(&device->running);
	guint64 top = busbar_speed_get_mbps(&device->capable);
	BusbarCell *cell;

	cell = busbar_row_add_cell(row, text != NULL ? text : "-",
	                           text == NULL ? BUSBAR_TONE_DIM : busbar_device_is_slow(device) ? BUSBAR_TONE_WARNING : BUSBAR_TONE_GOOD);
	if (text != NULL && top > 0)
		cell->meter = MIN((gdouble)busbar_speed_get_mbps(&device->running) / (gdouble)top, 1.0);
}

static void
add_capable_cell(
	BusbarRow         *row,
	const BusbarSpeed *speed
){
	g_autofree gchar *text = busbar_speed_to_string(speed);

	busbar_row_add_cell(row, text != NULL ? text : "-", text == NULL ? BUSBAR_TONE_DIM : BUSBAR_TONE_NORMAL);
}

static const gchar *
port_name(
	const BusbarSnapshot *snapshot,
	const BusbarDevice   *device
){
	const BusbarPort *port = busbar_snapshot_get_port(snapshot, device->port);

	return device->slot != NULL ? device->slot : port != NULL ? port->name : "-";
}

static void
add_issue(
	BusbarBlock       *list,
	const BusbarIssue *issue
){
	BusbarRow *row = busbar_block_add_row(list, issue->device);

	busbar_row_add_cell(row, issue->title, severity_tone(issue->severity));
	busbar_row_add_cell(row, issue->advice, BUSBAR_TONE_NORMAL);
}

/* The issues that pass the filter: those of a device that does, and those
 * whose own words do. */
static guint
add_issues(
	Build *b
){
	BusbarBlock *list = NULL;
	guint i;

	for (i = 0; i < b->state->issues->len; i++)
	{
		const BusbarIssue *issue = (const BusbarIssue *)g_ptr_array_index(b->state->issues, i);
		const BusbarDevice *device = busbar_snapshot_get_device(b->snapshot, issue->device);

		if (device != NULL ? !busbar_query_matches_device(b->query, b->snapshot, device)
		                   : !busbar_query_matches_text(b->query, issue->title))
			continue;
		if (list == NULL)
			list = busbar_document_add_block(b->doc, BUSBAR_BLOCK_LIST);
		add_issue(list, issue);
	}
	if (list == NULL)
		busbar_document_add_text(b->doc, BUSBAR_TONE_GOOD, b->state->issues->len == 0 ? "No issues found."
		                                                                              : "No issues match the filter.");
	return list != NULL ? list->rows->len : 0;
}

static void
nothing(
	Build       *b,
	const gchar *what
){
	busbar_document_add_text(b->doc, BUSBAR_TONE_DIM, busbar_query_is_empty(b->query) ? what : "Nothing matches the filter.");
}

/* What could not be read, at the end of a page it belongs on. */
static void
add_scan_notes(
	Build *b
){
	BusbarBlock *list;
	guint i;

	if (b->snapshot->notes->len == 0)
		return;
	busbar_document_add_heading(b->doc, 2, "Not shown");
	list = busbar_document_add_block(b->doc, BUSBAR_BLOCK_LIST);
	for (i = 0; i < b->snapshot->notes->len; i++)
		busbar_row_add_cell(busbar_block_add_row(list, NULL), (const gchar *)g_ptr_array_index(b->snapshot->notes, i),
		                    BUSBAR_TONE_DIM);
}

/* ── summary ─────────────────────────────────────────────────────────── */

static void
build_summary(
	Build *b
){
	BusbarBlock *tiles;
	BusbarRow *row;
	g_autofree gchar *speed = NULL;
	guint counts[3] = { 0, 0, 0 };
	guint devices = 0;
	guint links = 0;
	guint full = 0;
	guint free_ports = 0;
	guint i;

	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);

		if (!device->is_connected || !is_listed(b, device))
			continue;
		devices++;
		if (busbar_speed_is_known(&device->running))
		{
			links++;
			full += !busbar_device_is_slow(device);
		}
	}
	for (i = 0; i < b->snapshot->ports->len; i++)
		free_ports += ((const BusbarPort *)g_ptr_array_index(b->snapshot->ports, i))->is_free;
	for (i = 0; i < b->state->issues->len; i++)
		counts[((const BusbarIssue *)g_ptr_array_index(b->state->issues, i))->severity]++;

	tiles = busbar_document_add_block(b->doc, BUSBAR_BLOCK_TILES);
	add_tile(tiles, devices, "device", "devices", BUSBAR_TONE_NORMAL);
	speed = g_strdup_printf("%u of %u", full, links);
	row = busbar_block_add_row(tiles, NULL);
	busbar_row_add_cell(row, speed, full == links ? BUSBAR_TONE_GOOD : BUSBAR_TONE_WARNING);
	busbar_row_add_cell(row, "links at full speed", BUSBAR_TONE_NORMAL);
	add_tile(tiles, free_ports, "free USB port", "free USB ports", BUSBAR_TONE_NORMAL);
	if (counts[BUSBAR_SEVERITY_BAD] > 0)
		add_tile(tiles, counts[BUSBAR_SEVERITY_BAD], "problem", "problems", BUSBAR_TONE_BAD);
	if (counts[BUSBAR_SEVERITY_WARNING] > 0)
		add_tile(tiles, counts[BUSBAR_SEVERITY_WARNING], "warning", "warnings", BUSBAR_TONE_WARNING);
	if (counts[BUSBAR_SEVERITY_INFO] > 0)
		add_tile(tiles, counts[BUSBAR_SEVERITY_INFO], "note", "notes", BUSBAR_TONE_ACCENT);
	add_issues(b);
	add_scan_notes(b);
}

/* ── devices ─────────────────────────────────────────────────────────── */

static void
build_devices(
	Build *b
){
	BusbarBlock *table = NULL;
	gint bus = -1;
	guint i;

	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);
		BusbarRow *row;

		if (!is_listed(b, device))
			continue;
		if ((gint)device->bus != bus)
		{
			bus = (gint)device->bus;
			busbar_document_add_heading(b->doc, 2, busbar_bus_get_label(device->bus));
			table = busbar_document_add_table(b->doc, "Name|Kind|Runs at|Can do|Port|Id");
		}
		row = busbar_block_add_row(table, device->handle);
		busbar_row_add_cell(row, device->name, device->is_connected ? BUSBAR_TONE_NORMAL : BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, device->is_connected ? busbar_kind_get_label(device->kind) : "Away", BUSBAR_TONE_DIM);
		add_speed_cell(row, device);
		add_capable_cell(row, &device->capable);
		busbar_row_add_cell(row, port_name(b->snapshot, device), BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, device->handle, BUSBAR_TONE_DIM);
	}
	if (table == NULL)
		nothing(b, "No devices were found.");
}

/* ── one device ──────────────────────────────────────────────────────── */

static void
add_net_facts(
	BusbarBlock         *facts,
	const BusbarNetLink *net
){
	g_autofree gchar *line = busbar_net_link_to_string(net);
	guint64 errors = net->rx_errors + net->tx_errors;

	add_fact(facts, "Interface", net->interface, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Link", line, net->is_up ? BUSBAR_TONE_NORMAL : BUSBAR_TONE_DIM);
	if (net->max_mbps > 0)
		take_fact(facts, "Adapter can do", busbar_format_mbps(net->max_mbps), BUSBAR_TONE_NORMAL);
	if (net->partner_mbps > 0)
		take_fact(facts, "Other end offers", busbar_format_mbps(net->partner_mbps), BUSBAR_TONE_NORMAL);
	add_fact(facts, "Standard", net->standard, BUSBAR_TONE_NORMAL);
	if (net->is_up)
		take_fact(facts, "Errors", g_strdup_printf("%" G_GUINT64_FORMAT " in %" G_GUINT64_FORMAT " packets", errors,
		                                           net->rx_packets + net->tx_packets), BUSBAR_TONE_NORMAL);
}

static BusbarTone
health_tone(
	BusbarHealthStatus status
){
	return status == BUSBAR_HEALTH_GOOD ? BUSBAR_TONE_GOOD : status == BUSBAR_HEALTH_WARNING ? BUSBAR_TONE_WARNING
	     : status == BUSBAR_HEALTH_FAILING ? BUSBAR_TONE_BAD : BUSBAR_TONE_DIM;
}

static void
add_health_facts(
	BusbarBlock        *facts,
	const BusbarHealth *health
){
	add_fact(facts, "Health", busbar_health_status_get_label(health->status), health_tone(health->status));
	if (health->temperature_c != G_MININT)
		take_fact(facts, "Temperature", g_strdup_printf("%d °C", health->temperature_c),
		          health->temperature_c >= 70 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
	if (health->wear_percent >= 0)
		take_fact(facts, "Rated life used", g_strdup_printf("%d%%", health->wear_percent),
		          health->wear_percent >= 90 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
	if (health->spare_percent >= 0)
		take_fact(facts, "Spare blocks left", g_strdup_printf("%d%%", health->spare_percent), BUSBAR_TONE_NORMAL);
	if (health->power_on_hours >= 0)
		take_fact(facts, "Powered on", g_strdup_printf("%" G_GINT64_FORMAT " hours", health->power_on_hours), BUSBAR_TONE_NORMAL);
	if (health->media_errors >= 0)
		take_fact(facts, "Unrecovered errors", g_strdup_printf("%" G_GINT64_FORMAT, health->media_errors),
		          health->media_errors > 0 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
	add_fact(facts, "Drive reports", health->note, BUSBAR_TONE_WARNING);
}

static void
build_device(
	Build *b
){
	const BusbarDevice *device = busbar_snapshot_find_device(b->snapshot, b->options->device, NULL);
	const BusbarPort *port;
	g_autoptr(GPtrArray) notes = NULL;
	BusbarBlock *facts;
	BusbarBlock *list = NULL;
	guint i;

	/* busbar_page_build() has made sure that there is one */
	g_return_if_fail(device != NULL);
	port = busbar_snapshot_get_port(b->snapshot, device->port);
	g_free(b->doc->title);
	b->doc->title = NULL;
	{
		/* the document's own cleaning, for a title set late */
		g_autoptr(BusbarDocument) named = busbar_document_new(device->name);

		b->doc->title = g_steal_pointer(&named->title);
	}

	facts = busbar_document_add_block(b->doc, BUSBAR_BLOCK_FACTS);
	if (strcmp(device->name, device->model) != 0)
		add_fact(facts, "Model", device->model, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Kind", busbar_kind_get_label(device->kind), BUSBAR_TONE_NORMAL);
	add_fact(facts, "Connected by", device->bus_label, BUSBAR_TONE_NORMAL);
	if (!device->is_connected)
		add_fact(facts, "State", "Away", BUSBAR_TONE_DIM);
	take_fact(facts, "Runs at", busbar_speed_to_string(&device->running),
	          busbar_device_is_slow(device) ? BUSBAR_TONE_WARNING : BUSBAR_TONE_GOOD);
	take_fact(facts, "Can do", busbar_speed_to_string(&device->capable), BUSBAR_TONE_NORMAL);
	take_fact(facts, "Standard", busbar_speed_get_standard(&device->running), BUSBAR_TONE_NORMAL);
	add_fact(facts, "Held back by", busbar_limit_get_label(device->limit), BUSBAR_TONE_WARNING);
	if (port != NULL)
	{
		add_fact(facts, "Port", port->name, BUSBAR_TONE_NORMAL);
		take_fact(facts, "Port can do", busbar_speed_to_string(&port->capable), BUSBAR_TONE_NORMAL);
	}
	add_fact(facts, "Slot", busbar_device_get_fact(device, "Slot") == NULL ? device->slot : NULL, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Lanes from", busbar_lanes_get_label(device->lanes_from), BUSBAR_TONE_NORMAL);
	add_fact(facts, "Place", busbar_placement_get_label(device->placement), BUSBAR_TONE_NORMAL);
	add_fact(facts, "Maker", device->maker, BUSBAR_TONE_NORMAL);
	if (device->vendor_id != 0)
		take_fact(facts, "Vendor and product", g_strdup_printf("%04x:%04x", device->vendor_id, device->product_id), BUSBAR_TONE_NORMAL);
	add_fact(facts, "Driver", device->has_driver ? device->driver : "None", device->has_driver ? BUSBAR_TONE_NORMAL : BUSBAR_TONE_BAD);
	if (device->polling_hz > 0)
		take_fact(facts, "Polling rate", g_strdup_printf("%u Hz", device->polling_hz), BUSBAR_TONE_NORMAL);
	if (device->battery >= 0)
		take_fact(facts, "Battery", g_strdup_printf("%d%%", device->battery), device->battery < 15 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
	if (device->power_ma > 0)
		take_fact(facts, "May draw", g_strdup_printf("%u mA", device->power_ma), BUSBAR_TONE_NORMAL);
	if (device->net != NULL)
		add_net_facts(facts, device->net);
	if (device->health != NULL)
		add_health_facts(facts, device->health);
	if (device->is_removable)
		add_fact(facts, "Can be ejected", "Yes", BUSBAR_TONE_NORMAL);
	for (i = 0; i < device->facts->len; i++)
	{
		const BusbarFact *fact = (const BusbarFact *)g_ptr_array_index(device->facts, i);

		if (!fact->is_private || b->options->show_ids)
			add_fact(facts, fact->name, fact->value, BUSBAR_TONE_NORMAL);
	}
	add_fact(facts, "Id", device->handle, BUSBAR_TONE_DIM);

	for (i = 0; i < b->state->issues->len; i++)
	{
		const BusbarIssue *issue = (const BusbarIssue *)g_ptr_array_index(b->state->issues, i);

		if (g_strcmp0(issue->device, device->handle) != 0)
			continue;
		if (list == NULL)
		{
			busbar_document_add_heading(b->doc, 2, "Issues");
			list = busbar_document_add_block(b->doc, BUSBAR_BLOCK_LIST);
		}
		add_issue(list, issue);
	}
	notes = busbar_device_get_notes(device);
	if (notes->len > 0)
	{
		busbar_document_add_heading(b->doc, 2, "Good to know");
		list = busbar_document_add_block(b->doc, BUSBAR_BLOCK_LIST);
		for (i = 0; i < notes->len; i++)
			busbar_row_add_cell(busbar_block_add_row(list, NULL), (const gchar *)g_ptr_array_index(notes, i), BUSBAR_TONE_NORMAL);
	}
}

/* ── ports ───────────────────────────────────────────────────────────── */

static void
build_ports(
	Build *b
){
	BusbarBlock *table = NULL;
	gint bus = -1;
	guint i;
	guint k;

	for (i = 0; i < b->snapshot->ports->len; i++)
	{
		const BusbarPort *port = (const BusbarPort *)g_ptr_array_index(b->snapshot->ports, i);
		g_autoptr(GString) names = NULL;
		const gchar *place = busbar_placement_get_label(port->placement);
		const gchar *link = NULL;
		BusbarRow *row;

		if (!busbar_query_matches_port(b->query, b->snapshot, port))
			continue;
		names = g_string_new(NULL);
		for (k = 0; k < b->snapshot->devices->len; k++)
		{
			const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, k);

			if (g_strcmp0(device->port, port->id) != 0)
				continue;
			/* a USB 3 hub is two devices of the same name in one port */
			if (strstr(names->str, device->name) == NULL)
				g_string_append_printf(names, "%s%s", names->len > 0 ? ", " : "", device->name);
			link = device->handle;
		}
		if ((gint)port->bus != bus)
		{
			bus = (gint)port->bus;
			busbar_document_add_heading(b->doc, 2, busbar_bus_get_label(port->bus));
			table = busbar_document_add_table(b->doc, "Port|Can do|In it|Place|About");
		}
		row = busbar_block_add_row(table, link);
		busbar_row_add_cell(row, port->name, BUSBAR_TONE_NORMAL);
		add_capable_cell(row, &port->capable);
		busbar_row_add_cell(row, port->is_free ? "Free" : names->len > 0 ? names->str : "-",
		                    port->is_free ? BUSBAR_TONE_GOOD : names->len > 0 ? BUSBAR_TONE_NORMAL : BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, place != NULL ? place : "-", BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, port->spec != NULL ? port->spec : "-", BUSBAR_TONE_DIM);
	}
	if (table == NULL)
		nothing(b, "No ports were found.");
}

/* ── board ───────────────────────────────────────────────────────────── */

static void
add_lanes(
	Build       *b,
	BusbarLanes  lanes,
	const gchar *heading
){
	BusbarBlock *table = NULL;
	guint i;

	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);
		BusbarRow *row;

		/* the devices with a PCIe link of their own: a mouse is behind a
		 * controller, but says nothing about the board */
		if (device->lanes_from != lanes || !is_listed(b, device) || device->running.kind != BUSBAR_SPEED_PCIE)
			continue;
		if (table == NULL)
		{
			busbar_document_add_heading(b->doc, 2, heading);
			table = busbar_document_add_table(b->doc, "Name|Runs at|Can do|Slot");
		}
		row = busbar_block_add_row(table, device->handle);
		busbar_row_add_cell(row, device->name, BUSBAR_TONE_NORMAL);
		add_speed_cell(row, device);
		add_capable_cell(row, &device->capable);
		busbar_row_add_cell(row, port_name(b->snapshot, device), BUSBAR_TONE_DIM);
	}
}

static void
build_board(
	Build *b
){
	const BusbarBoard *board = b->snapshot->board;
	BusbarBlock *facts;
	guint i;

	if (board == NULL)
	{
		busbar_document_add_text(b->doc, BUSBAR_TONE_DIM, "The firmware does not say what board this is.");
		return;
	}
	facts = busbar_document_add_block(b->doc, BUSBAR_BLOCK_FACTS);
	add_fact(facts, "Computer", board->product, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Board", board->model, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Maker", board->maker, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Revision", board->version, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Processor", board->cpu, BUSBAR_TONE_NORMAL);
	add_fact(facts, "Chipset", board->chipset, BUSBAR_TONE_NORMAL);
	take_fact(facts, "Chipset link", busbar_speed_to_string(&board->chipset_link), BUSBAR_TONE_NORMAL);
	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);

		if (device->kind == BUSBAR_KIND_FIRMWARE)
			add_fact(facts, "Firmware", device->name, BUSBAR_TONE_NORMAL);
	}
	add_lanes(b, BUSBAR_LANES_CPU, "Lanes from the processor");
	add_lanes(b, BUSBAR_LANES_CHIPSET, "Lanes from the chipset");
	add_lanes(b, BUSBAR_LANES_UNKNOWN, "Lanes from somewhere unknown");
	if (board->slots->len > 0)
	{
		BusbarBlock *table;

		busbar_document_add_heading(b->doc, 2, "Slots");
		table = busbar_document_add_table(b->doc, "Slot|Type|Lanes|In use|Lanes from");
		for (i = 0; i < board->slots->len; i++)
		{
			const BusbarSlot *slot = (const BusbarSlot *)g_ptr_array_index(board->slots, i);
			BusbarRow *row = busbar_block_add_row(table, NULL);
			g_autofree gchar *width = slot->width > 0 ? g_strdup_printf("x%u", slot->width) : g_strdup("-");
			const gchar *from = busbar_lanes_get_label(slot->lanes_from);

			busbar_row_add_cell(row, slot->name, BUSBAR_TONE_NORMAL);
			busbar_row_add_cell(row, slot->is_m2 ? "M.2" : "PCIe", BUSBAR_TONE_NORMAL);
			busbar_row_add_cell(row, width, BUSBAR_TONE_NORMAL);
			busbar_row_add_cell(row, slot->in_use ? "Yes" : "Free", slot->in_use ? BUSBAR_TONE_NORMAL : BUSBAR_TONE_GOOD);
			busbar_row_add_cell(row, from != NULL ? from : "-", BUSBAR_TONE_DIM);
		}
	}
	else
		busbar_document_add_text(b->doc, BUSBAR_TONE_DIM, board->is_portable
		                         ? "Laptops rarely list their slots."
		                         : "The board's slots are in a table that only root may read.");
}

/* ── memory ──────────────────────────────────────────────────────────── */

static void
build_memory(
	Build *b
){
	const BusbarPort *slots = busbar_snapshot_get_port(b->snapshot, "mem:slots");
	BusbarBlock *table = NULL;
	guint i;
	guint k;

	if (slots != NULL)
		busbar_document_add_text(b->doc, BUSBAR_TONE_NORMAL, slots->spec);
	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);
		const gchar *part = busbar_device_get_fact(device, "Part number");
		BusbarRow *row;

		if (device->bus != BUSBAR_BUS_MEMORY || !is_listed(b, device))
			continue;
		if (table == NULL)
			table = busbar_document_add_table(b->doc, "Module|Slot|Runs at|Rated for|Part number");
		row = busbar_block_add_row(table, device->handle);
		busbar_row_add_cell(row, device->name, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, device->slot != NULL ? device->slot : "-", BUSBAR_TONE_DIM);
		add_speed_cell(row, device);
		add_capable_cell(row, &device->capable);
		busbar_row_add_cell(row, part != NULL ? part : "-", BUSBAR_TONE_DIM);
	}
	if (table == NULL)
	{
		nothing(b, "The memory modules could not be read.");
		return;
	}
	for (i = 0; i < table->rows->len; i++)
	{
		const BusbarRow *row = (const BusbarRow *)g_ptr_array_index(table->rows, i);
		const BusbarDevice *device = busbar_snapshot_get_device(b->snapshot, row->link);
		g_autoptr(GPtrArray) notes = busbar_device_get_notes(device);

		for (k = 0; k < notes->len; k++)
			busbar_document_add_text(b->doc, BUSBAR_TONE_ACCENT, (const gchar *)g_ptr_array_index(notes, k));
		for (k = 0; k < b->state->issues->len; k++)
		{
			const BusbarIssue *issue = (const BusbarIssue *)g_ptr_array_index(b->state->issues, k);

			if (g_strcmp0(issue->device, device->handle) == 0)
				add_issue(busbar_document_add_block(b->doc, BUSBAR_BLOCK_LIST), issue);
		}
	}
}

/* ── power ───────────────────────────────────────────────────────────── */

static gchar *
milliwatts(
	guint mw
){
	return mw % 1000 == 0 ? g_strdup_printf("%u W", mw / 1000) : g_strdup_printf("%.1f W", (gdouble)mw / 1000.0);
}

static void
build_power(
	Build *b
){
	BusbarBlock *facts;
	guint shown = 0;
	guint i;
	guint k;

	for (i = 0; i < b->snapshot->power->len; i++)
	{
		const BusbarPower *power = (const BusbarPower *)g_ptr_array_index(b->snapshot->power, i);
		g_autofree gchar *hay = g_strjoin(" ", power->name, power->status != NULL ? power->status : "", NULL);

		if (!busbar_query_matches_text(b->query, hay))
			continue;
		shown++;
		busbar_document_add_heading(b->doc, 2, power->name);
		facts = busbar_document_add_block(b->doc, BUSBAR_BLOCK_FACTS);
		add_fact(facts, "State", power->status, power->is_connected ? BUSBAR_TONE_NORMAL : BUSBAR_TONE_DIM);
		if (power->capacity >= 0)
			take_fact(facts, "Charge", g_strdup_printf("%d%%", power->capacity), power->capacity < 15 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
		if (power->millivolts > 0 && power->milliamps > 0)
			take_fact(facts, power->kind == BUSBAR_POWER_USB_C ? "Agreed on" : "Now",
			          g_strdup_printf("%.1f V, %.2f A (%.1f W)", (gdouble)power->millivolts / 1000.0, (gdouble)power->milliamps / 1000.0,
			                          (gdouble)power->millivolts * (gdouble)power->milliamps / 1e6), BUSBAR_TONE_NORMAL);
		if (power->offered_mw > 0)
			take_fact(facts, "Charger offers", milliwatts(power->offered_mw), BUSBAR_TONE_NORMAL);
		if (power->wanted_mw > 0)
			take_fact(facts, "Computer can take", milliwatts(power->wanted_mw), BUSBAR_TONE_NORMAL);
		for (k = 0; k < power->offers->len; k++)
			add_fact(facts, k == 0 ? "Profiles" : "", (const gchar *)g_ptr_array_index(power->offers, k), BUSBAR_TONE_NORMAL);
		add_fact(facts, "Power by", power->mode, BUSBAR_TONE_NORMAL);
		add_fact(facts, "Data", g_strcmp0(power->data_role, "host") == 0 ? "The computer is the host"
		                      : g_strcmp0(power->data_role, "device") == 0 ? "The computer is the device" : NULL, BUSBAR_TONE_NORMAL);
		add_fact(facts, "Cable", power->cable, BUSBAR_TONE_NORMAL);
		if (power->health >= 0)
			take_fact(facts, "Holds", g_strdup_printf("%d%% of what it did when new", power->health),
			          power->health < 60 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
		if (power->cycles > 0)
			take_fact(facts, "Charge cycles", g_strdup_printf("%d", power->cycles), BUSBAR_TONE_NORMAL);
	}
	if (shown == 0)
		nothing(b, "No USB-C socket, battery or power supply reports anything.");
}

/* ── network and storage ─────────────────────────────────────────────── */

static void
build_network(
	Build *b
){
	BusbarBlock *table = NULL;
	guint i;

	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);
		g_autofree gchar *link = NULL;
		g_autofree gchar *best = NULL;
		g_autofree gchar *errors = NULL;
		BusbarRow *row;

		if (device->net == NULL || !is_listed(b, device))
			continue;
		if (table == NULL)
			table = busbar_document_add_table(b->doc, "Interface|Adapter|Link|Can do|Standard|Errors");
		link = busbar_net_link_to_string(device->net);
		best = device->net->max_mbps > 0 ? busbar_format_mbps(device->net->max_mbps) : g_strdup("-");
		errors = g_strdup_printf("%" G_GUINT64_FORMAT, device->net->rx_errors + device->net->tx_errors);
		row = busbar_block_add_row(table, device->handle);
		busbar_row_add_cell(row, device->net->interface, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, device->name, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, link, !device->net->is_up ? BUSBAR_TONE_DIM
		                             : device->net->max_mbps > device->net->mbps ? BUSBAR_TONE_WARNING : BUSBAR_TONE_GOOD);
		busbar_row_add_cell(row, best, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, device->net->standard != NULL ? device->net->standard : device->net->is_wireless ? "Wi-Fi" : "Ethernet",
		                    BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, errors, BUSBAR_TONE_DIM);
	}
	if (table == NULL)
		nothing(b, "No network adapter was found.");
}

static void
build_storage(
	Build *b
){
	BusbarBlock *table = NULL;
	guint i;

	for (i = 0; i < b->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);
		const BusbarHealth *health = device->health;
		g_autofree gchar *size = NULL;
		g_autofree gchar *heat = NULL;
		g_autofree gchar *wear = NULL;
		BusbarHealthStatus status = health != NULL ? health->status : BUSBAR_HEALTH_UNKNOWN;
		BusbarRow *row;

		if (device->kind != BUSBAR_KIND_STORAGE || !is_listed(b, device))
			continue;
		if (table == NULL)
			table = busbar_document_add_table(b->doc, "Drive|Size|Connected by|Runs at|Can do|Health|Temp|Life used");
		size = device->size_bytes > 0 ? g_format_size(device->size_bytes) : g_strdup("-");
		heat = health != NULL && health->temperature_c != G_MININT ? g_strdup_printf("%d °C", health->temperature_c) : g_strdup("-");
		wear = health != NULL && health->wear_percent >= 0 ? g_strdup_printf("%d%%", health->wear_percent) : g_strdup("-");
		row = busbar_block_add_row(table, device->handle);
		busbar_row_add_cell(row, device->name, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, size, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, device->bus_label, BUSBAR_TONE_DIM);
		add_speed_cell(row, device);
		add_capable_cell(row, &device->capable);
		busbar_row_add_cell(row, busbar_health_status_get_label(status), health_tone(status));
		busbar_row_add_cell(row, heat, health != NULL && health->temperature_c >= 70 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, wear, health != NULL && health->wear_percent >= 90 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
	}
	if (table == NULL)
		nothing(b, "No drive was found.");
}

/* ── issues and log ──────────────────────────────────────────────────── */

static void
build_issues(
	Build *b
){
	add_issues(b);
}

static void
build_log(
	Build *b
){
	BusbarBlock *table = NULL;
	guint i;

	/* the newest first: that is what somebody looks for */
	for (i = b->state->events->len; i > 0; i--)
	{
		const BusbarEvent *event = (const BusbarEvent *)g_ptr_array_index(b->state->events, i - 1);
		g_autoptr(GDateTime) when = g_date_time_new_from_unix_local(event->at);
		g_autofree gchar *time = when != NULL ? g_date_time_format(when, "%Y-%m-%d %H:%M:%S") : NULL;
		g_autofree gchar *hay = g_strjoin(" ", event->name, busbar_event_kind_get_label(event->kind),
		                                  event->bus != NULL ? event->bus : "", event->device, NULL);
		BusbarRow *row;

		if (!busbar_query_matches_text(b->query, hay))
			continue;
		if (table == NULL)
			table = busbar_document_add_table(b->doc, "Time|What|Device|Bus|Details");
		row = busbar_block_add_row(table, event->device);
		busbar_row_add_cell(row, time, BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, busbar_event_kind_get_label(event->kind),
		                    event->kind == BUSBAR_EVENT_DROPOUT ? BUSBAR_TONE_BAD : event->kind == BUSBAR_EVENT_CONNECTED ? BUSBAR_TONE_GOOD
		                    : event->kind == BUSBAR_EVENT_SPEED ? BUSBAR_TONE_WARNING : BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, event->name, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, event->bus != NULL ? event->bus : "-", BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, event->detail != NULL ? event->detail : "", BUSBAR_TONE_DIM);
	}
	if (table == NULL)
		nothing(b, "Nothing is logged yet. busbar records what is plugged in and out while a client or \"busbar watch\" runs.");
}

/* ── tree ────────────────────────────────────────────────────────────── */

typedef struct
{
	Build       *b;
	BusbarBlock *table;
	gboolean    *wanted;	/* by a device's place in the snapshot */
	gboolean    *done;
} Tree;

static const BusbarDevice *
device_at(
	const Build *b,
	guint        i
){
	return (const BusbarDevice *)g_ptr_array_index(b->snapshot->devices, i);
}

/* Which device @device is plugged into, or -1. */
static gint
find_parent(
	const Build        *b,
	const BusbarDevice *device
){
	guint i;

	for (i = 0; device->parent != NULL && i < b->snapshot->devices->len; i++)
		if (device_at(b, i) != device && strcmp(device_at(b, i)->id, device->parent) == 0)
			return (gint)i;
	return -1;
}

/* @index and what is plugged into it.  @done keeps a loop, which only
 * nonsense from the kernel could make, from running forever. */
static void
add_branch(
	Tree        *tree,
	guint        index,
	const gchar *indent,
	const gchar *branch,
	const gchar *below
){
	const BusbarDevice *device = device_at(tree->b, index);
	g_autofree gchar *name = g_strconcat(indent, branch, device->name, NULL);
	g_autofree gchar *inner = g_strconcat(indent, below, NULL);
	BusbarRow *row = busbar_block_add_row(tree->table, device->handle);
	gint last = -1;
	guint i;

	tree->done[index] = TRUE;
	busbar_row_add_cell(row, name, device->is_hidden || !device->is_connected ? BUSBAR_TONE_DIM : BUSBAR_TONE_NORMAL);
	add_speed_cell(row, device);
	add_capable_cell(row, &device->capable);
	busbar_row_add_cell(row, port_name(tree->b->snapshot, device), BUSBAR_TONE_DIM);
	for (i = 0; i < tree->b->snapshot->devices->len; i++)
		if (tree->wanted[i] && !tree->done[i] && find_parent(tree->b, device_at(tree->b, i)) == (gint)index)
			last = (gint)i;
	for (i = 0; (gint)i <= last; i++)
		if (tree->wanted[i] && !tree->done[i] && find_parent(tree->b, device_at(tree->b, i)) == (gint)index)
			add_branch(tree, i, inner, (gint)i == last ? "└─ " : "├─ ", (gint)i == last ? "   " : "│  ");
}

static void
build_tree(
	Build *b
){
	guint n = b->snapshot->devices->len;
	g_autofree gboolean *wanted = g_new0(gboolean, n + 1);
	g_autofree gboolean *done = g_new0(gboolean, n + 1);
	Tree tree;
	gint bus = -1;
	guint i;

	tree.b = b;
	tree.table = NULL;
	tree.wanted = wanted;
	tree.done = done;
	/* what matches, and whatever it hangs on */
	for (i = 0; i < n; i++)
	{
		gint up = (gint)i;

		if ((device_at(b, i)->is_hidden && !b->options->show_all) || !busbar_query_matches_device(b->query, b->snapshot, device_at(b, i)))
			continue;
		while (up >= 0 && !wanted[up])
		{
			wanted[up] = TRUE;
			up = find_parent(b, device_at(b, (guint)up));
		}
	}
	for (i = 0; i < n; i++)
	{
		const BusbarDevice *device = device_at(b, i);

		if (!wanted[i] || done[i] || find_parent(b, device) >= 0)
			continue;
		if ((gint)device->bus != bus)
		{
			bus = (gint)device->bus;
			busbar_document_add_heading(b->doc, 2, busbar_bus_get_label(device->bus));
			tree.table = busbar_document_add_table(b->doc, "Name|Runs at|Can do|Port");
		}
		add_branch(&tree, i, "", "", "");
	}
	if (tree.table == NULL)
		nothing(b, "No devices were found.");
}

/* ── fleet ───────────────────────────────────────────────────────────── */

static gint
compare_machines(
	gconstpointer a,
	gconstpointer b
){
	const BusbarMachine *x = *(const BusbarMachine * const *)a;
	const BusbarMachine *y = *(const BusbarMachine * const *)b;

	if (x->bad != y->bad)
		return x->bad > y->bad ? -1 : 1;
	if (x->warnings != y->warnings)
		return x->warnings > y->warnings ? -1 : 1;
	return g_utf8_collate(x->name, y->name);
}

static gchar *
describe_age(
	gint64 seconds
){
	if (seconds < 120)
		return g_strdup("Just now");
	if (seconds < 2 * 3600)
		return g_strdup_printf("%" G_GINT64_FORMAT " minutes ago", seconds / 60);
	if (seconds < 2 * DAY_SECONDS)
		return g_strdup_printf("%" G_GINT64_FORMAT " hours ago", seconds / 3600);
	return g_strdup_printf("%" G_GINT64_FORMAT " days ago", seconds / DAY_SECONDS);
}

static void
build_fleet(
	Build *b
){
	g_autoptr(GPtrArray) sorted = g_ptr_array_new();
	BusbarBlock *table = NULL;
	guint i;

	for (i = 0; i < b->state->fleet->len; i++)
		g_ptr_array_add(sorted, g_ptr_array_index(b->state->fleet, i));
	g_ptr_array_sort(sorted, compare_machines);
	for (i = 0; i < sorted->len; i++)
	{
		const BusbarMachine *machine = (const BusbarMachine *)g_ptr_array_index(sorted, i);
		gint64 age = MAX(b->snapshot->taken_at - machine->taken_at, 0);
		g_autofree gchar *links = g_strdup_printf("%u of %u", machine->full, machine->links);
		g_autofree gchar *found = NULL;
		g_autofree gchar *seen = machine->taken_at > 0 ? describe_age(age) : g_strdup("-");
		g_autofree gchar *devices = g_strdup_printf("%u", machine->devices);
		g_autofree gchar *hay = g_strjoin(" ", machine->name, machine->worst != NULL ? machine->worst : "", NULL);
		BusbarRow *row;

		if (!busbar_query_matches_text(b->query, hay))
			continue;
		found = machine->bad > 0 && machine->warnings == 0 ? g_strdup_printf("%u bad", machine->bad)
		      : machine->bad > 0 ? g_strdup_printf("%u bad, %u warning%s", machine->bad, machine->warnings, machine->warnings == 1 ? "" : "s")
		      : machine->warnings > 0 ? g_strdup_printf("%u warning%s", machine->warnings, machine->warnings == 1 ? "" : "s")
		      : g_strdup("Fine");
		if (table == NULL)
			table = busbar_document_add_table(b->doc, "Computer|State|Devices|At full speed|Seen|Worst");
		row = busbar_block_add_row(table, NULL);
		busbar_row_add_cell(row, machine->name, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, found, machine->bad > 0 ? BUSBAR_TONE_BAD : machine->warnings > 0 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_GOOD);
		busbar_row_add_cell(row, devices, BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, links, machine->full < machine->links ? BUSBAR_TONE_WARNING : BUSBAR_TONE_GOOD);
		busbar_row_add_cell(row, seen, age > DAY_SECONDS ? BUSBAR_TONE_WARNING : BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, machine->worst != NULL ? machine->worst : "-", BUSBAR_TONE_DIM);
	}
	if (table == NULL)
		nothing(b, "No other computer is known. Set fleet.folder to a folder that your computers share.");
}

/* ── the registry ────────────────────────────────────────────────────── */

static const struct
{
	const gchar *name;
	const gchar *title;
	const gchar *description;
	const gchar *icon;
	BuildFunc    build;
} pages[BUSBAR_N_PAGES] =
{
	{ "summary", "Summary", "Counts, and everything worth a look", "view-grid-symbolic", build_summary },
	{ "devices", "Devices", "Every device, with the speed it runs at and could", "view-list-symbolic", build_devices },
	{ "tree", "Tree", "What is plugged into what, hubs included", "view-continuous-symbolic", build_tree },
	{ "device", "Device", "One device in full", "dialog-information-symbolic", build_device },
	{ "ports", "Ports", "Every port, what it can do and what is in it", "drive-removable-media-usb-symbolic", build_ports },
	{ "board", "Board", "The board, and where PCIe lanes come from", "computer-symbolic", build_board },
	{ "memory", "Memory", "Memory modules, running and rated speed", "media-flash-symbolic", build_memory },
	{ "power", "Power", "USB-C sockets, chargers and batteries", "battery-symbolic", build_power },
	{ "network", "Network", "Wired and Wi-Fi links", "network-wired-symbolic", build_network },
	{ "storage", "Storage", "Drives, their links and their health", "drive-harddisk-symbolic", build_storage },
	{ "issues", "Issues", "What is wrong, and what to try", "dialog-warning-symbolic", build_issues },
	{ "log", "Log", "What was plugged in and out", "document-open-recent-symbolic", build_log },
	{ "fleet", "Fleet", "Your computers that share a folder, worst first", "network-workgroup-symbolic", build_fleet }
};

/**
 * busbar_page_get_name:
 * @page: a page
 *
 * Returns: (transfer none): its name, which is the CLI's command for it
 */
const gchar *
busbar_page_get_name(
	BusbarPage page
){
	g_return_val_if_fail((guint)page < BUSBAR_N_PAGES, NULL);

	return pages[page].name;
}

/**
 * busbar_page_get_title:
 * @page: a page
 *
 * Returns: (transfer none): its title
 */
const gchar *
busbar_page_get_title(
	BusbarPage page
){
	g_return_val_if_fail((guint)page < BUSBAR_N_PAGES, NULL);

	return pages[page].title;
}

/**
 * busbar_page_get_description:
 * @page: a page
 *
 * Returns: (transfer none): one line about it
 */
const gchar *
busbar_page_get_description(
	BusbarPage page
){
	g_return_val_if_fail((guint)page < BUSBAR_N_PAGES, NULL);

	return pages[page].description;
}

/**
 * busbar_page_get_icon_name:
 * @page: a page
 *
 * Returns: (transfer none): a freedesktop icon name for it
 */
const gchar *
busbar_page_get_icon_name(
	BusbarPage page
){
	g_return_val_if_fail((guint)page < BUSBAR_N_PAGES, NULL);

	return pages[page].icon;
}

/**
 * busbar_page_from_name:
 * @name: a page's name
 * @page: (out): the page
 *
 * Returns: whether there is one; "list" is read as "devices"
 */
gboolean
busbar_page_from_name(
	const gchar *name,
	BusbarPage  *page
){
	guint i;

	if (g_strcmp0(name, "list") == 0)
		name = "devices";
	for (i = 0; i < BUSBAR_N_PAGES; i++)
		if (g_strcmp0(name, pages[i].name) == 0)
		{
			*page = (BusbarPage)i;
			return TRUE;
		}
	return FALSE;
}

static const BusbarPageOptions no_options;

/**
 * busbar_page_build:
 * @page: which page
 * @state: what to build it from
 * @options: (nullable): what to put on it
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the page; %NULL only for
 *   %BUSBAR_PAGE_DEVICE when no single device matches
 */
BusbarDocument *
busbar_page_build(
	BusbarPage                page,
	const BusbarState        *state,
	const BusbarPageOptions  *options,
	GError                  **error
){
	g_autoptr(BusbarQuery) query = NULL;
	Build b;

	g_return_val_if_fail((guint)page < BUSBAR_N_PAGES, NULL);

	b.options = options != NULL ? options : &no_options;
	if (page == BUSBAR_PAGE_DEVICE &&
	    busbar_snapshot_find_device(state->snapshot, b.options->device != NULL ? b.options->device : "", error) == NULL)
		return NULL;
	query = busbar_query_new(page == BUSBAR_PAGE_DEVICE ? NULL : b.options->filter);
	b.state = state;
	b.snapshot = state->snapshot;
	b.query = query;
	b.doc = busbar_document_new(pages[page].title);
	pages[page].build(&b);
	/* a tree in another order is no tree */
	if (b.options->sort != NULL && page != BUSBAR_PAGE_TREE && !busbar_document_sort(b.doc, b.options->sort, error))
		g_clear_pointer(&b.doc, busbar_document_unref);
	return b.doc;
}

/**
 * busbar_report_build:
 * @state: what to build it from
 * @options: (nullable): what to put in it
 *
 * Every page in one document, for a file somebody keeps or sends.
 *
 * Returns: (transfer full): the report
 */
BusbarDocument *
busbar_report_build(
	const BusbarState       *state,
	const BusbarPageOptions *options
){
	g_autoptr(GDateTime) when = g_date_time_new_from_unix_local(state->snapshot->taken_at);
	g_autofree gchar *time = when != NULL ? g_date_time_format(when, "%Y-%m-%d %H:%M %Z") : NULL;
	g_autofree gchar *title = g_strdup_printf("Hardware report for %s", state->snapshot->host != NULL ? state->snapshot->host : "this computer");
	g_autofree gchar *line = g_strdup_printf("Taken %s by busbar %s.", time, busbar_get_version_string());
	BusbarDocument *report;
	guint i;

	report = busbar_document_new(title);
	busbar_document_add_text(report, BUSBAR_TONE_DIM, line);
	for (i = 0; i < BUSBAR_N_PAGES; i++)
	{
		g_autoptr(BusbarDocument) page = NULL;

		/* one device has no page of its own here, and the summary already
		 * has every issue */
		if (i == BUSBAR_PAGE_DEVICE || i == BUSBAR_PAGE_TREE || i == BUSBAR_PAGE_ISSUES || (i == BUSBAR_PAGE_FLEET && state->fleet->len == 0))
			continue;
		page = busbar_page_build((BusbarPage)i, state, options, NULL);
		busbar_document_add_heading(report, 1, page->title);
		while (page->blocks->len > 0)
			g_ptr_array_add(report->blocks, g_ptr_array_steal_index(page->blocks, 0));
	}
	return report;
}

/* ── writing ─────────────────────────────────────────────────────────── */

static gchar *
render_document(
	BusbarDocument            *document,
	const BusbarRenderOptions *render
){
	switch (render->format)
	{
	case BUSBAR_FORMAT_MARKDOWN:
		return busbar_document_to_markdown(document);
	case BUSBAR_FORMAT_ORG:
		return busbar_document_to_org(document);
	case BUSBAR_FORMAT_HTML:
		return busbar_document_to_html(document, render->theme);
	case BUSBAR_FORMAT_CSV:
		return busbar_document_to_csv(document);
	case BUSBAR_FORMAT_TEXT:
	case BUSBAR_FORMAT_JSON:
	case BUSBAR_FORMAT_YAML:
	default:
		return busbar_document_to_text(document, render->width, render->color, render->theme);
	}
}

/**
 * busbar_page_render:
 * @page: which page
 * @state: what to build it from
 * @options: (nullable): what to put on it
 * @render: how to write it
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): the page in any format; %NULL only
 *   for %BUSBAR_PAGE_DEVICE when no single device matches
 */
gchar *
busbar_page_render(
	BusbarPage                  page,
	const BusbarState          *state,
	const BusbarPageOptions    *options,
	const BusbarRenderOptions  *render,
	GError                    **error
){
	g_autoptr(BusbarDocument) document = NULL;

	if (render->format == BUSBAR_FORMAT_JSON || render->format == BUSBAR_FORMAT_YAML)
		return busbar_page_to_data(page, state, options, render->format == BUSBAR_FORMAT_YAML, error);
	document = busbar_page_build(page, state, options, error);
	return document != NULL ? render_document(document, render) : NULL;
}

/**
 * busbar_report_render:
 * @state: what to build it from
 * @options: (nullable): what to put in it
 * @render: how to write it
 *
 * Returns: (transfer full): every page, in any format
 */
gchar *
busbar_report_render(
	const BusbarState         *state,
	const BusbarPageOptions   *options,
	const BusbarRenderOptions *render
){
	g_autoptr(BusbarDocument) report = NULL;

	if (render->format == BUSBAR_FORMAT_JSON || render->format == BUSBAR_FORMAT_YAML)
		return busbar_report_to_data(state, options, render->format == BUSBAR_FORMAT_YAML);
	report = busbar_report_build(state, options);
	return render_document(report, render);
}
