/* busbar-fleet.c - the other computers that share a folder with this one
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * There is no server.  Each computer writes its summary page as JSON into
 * a folder they all see, over NFS or Syncthing or whatever, and reads the
 * others'.  What is in there was written by another computer, so it is
 * read with care: sizes are capped and every field may be missing.
 */

#include "busbar.h"
#include "fleet/busbar-fleet-private.h"
#include "util/busbar-io-private.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define MAX_FILE     (4 * 1024 * 1024)
#define MAX_MACHINES 500

G_DEFINE_BOXED_TYPE(BusbarMachine, busbar_machine, busbar_machine_copy, busbar_machine_free)

/**
 * busbar_machine_copy:
 * @self: a computer
 *
 * Returns: (transfer full): a copy
 */
BusbarMachine *
busbar_machine_copy(
	const BusbarMachine *self
){
	BusbarMachine *copy = (BusbarMachine *)g_memdup2(self, sizeof *self);

	copy->name = g_strdup(self->name);
	copy->worst = g_strdup(self->worst);
	return copy;
}

/**
 * busbar_machine_free:
 * @self: (transfer full): a computer
 */
void
busbar_machine_free(
	BusbarMachine *self
){
	g_free(self->name);
	g_free(self->worst);
	g_free(self);
}

static guint
get_count(
	JsonObject  *object,
	const gchar *name
){
	return object != NULL ? (guint)CLAMP(json_object_get_int_member_with_default(object, name, 0), 0, 1000000) : 0;
}

/* NULL when @text is not a summary busbar wrote. */
BusbarMachine *
busbar_machine_from_json(
	const gchar *name,
	const gchar *text
){
	g_autoptr(JsonNode) root = json_from_string(text, NULL);
	JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT(root) ? json_node_get_object(root) : NULL;
	JsonNode *node;
	JsonObject *counts;
	BusbarMachine *self;
	g_autoptr(GDateTime) when = NULL;

	if (object == NULL || !json_object_has_member(object, "schema"))
		return NULL;
	self = g_new0(BusbarMachine, 1);
	self->name = g_strdup(name);
	when = g_date_time_new_from_iso8601(json_object_get_string_member_with_default(object, "taken_at", ""), NULL);
	self->taken_at = when != NULL ? g_date_time_to_unix(when) : 0;
	self->devices = get_count(object, "devices");
	self->links = get_count(object, "links");
	self->full = get_count(object, "links_at_full_speed");
	node = json_object_get_member(object, "issue_counts");
	counts = node != NULL && JSON_NODE_HOLDS_OBJECT(node) ? json_node_get_object(node) : NULL;
	self->bad = get_count(counts, "bad");
	self->warnings = get_count(counts, "warning");
	self->notes = get_count(counts, "info");
	/* they are written worst first */
	node = json_object_get_member(object, "issues");
	if (node != NULL && JSON_NODE_HOLDS_ARRAY(node) && json_array_get_length(json_node_get_array(node)) > 0)
	{
		JsonNode *first = json_array_get_element(json_node_get_array(node), 0);

		if (JSON_NODE_HOLDS_OBJECT(first))
			self->worst = g_strdup(json_object_get_string_member_with_default(json_node_get_object(first), "title", NULL));
	}
	return self;
}

/* A file name for a computer: no path, nothing hidden. */
gchar *
busbar_fleet_file_name(
	const gchar *name
){
	g_autofree gchar *safe = g_strndup(name, 100);

	g_strcanon(safe, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.", '_');
	if (*safe == '.' || *safe == '\0')
		return g_strdup_printf("_%s.json", safe);
	return g_strdup_printf("%s.json", safe);
}

GPtrArray *
busbar_fleet_load(
	const gchar *folder
){
	GPtrArray *machines = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_machine_free);
	g_autoptr(GPtrArray) names = busbar_io_list(folder);
	guint i;

	for (i = 0; i < names->len && machines->len < MAX_MACHINES; i++)
	{
		const gchar *file = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *name = NULL;
		BusbarMachine *machine;

		if (!g_str_has_suffix(file, ".json") || *file == '.')
			continue;
		path = g_build_filename(folder, file, NULL);
		text = busbar_io_read(path, MAX_FILE, NULL, NULL);
		name = g_strndup(file, strlen(file) - strlen(".json"));
		machine = text != NULL ? busbar_machine_from_json(name, text) : NULL;
		if (machine != NULL)
			g_ptr_array_add(machines, machine);
	}
	return machines;
}
