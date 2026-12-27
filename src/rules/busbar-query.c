/* busbar-query.c - the filter language: "bus:usb is:slow speed:<5g"
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * Anything that is not a known key with a known value is a plain word, so
 * half-typed text in a search field still finds something.
 */

#include "busbar.h"

#include <string.h>

typedef enum
{
	TERM_WORD,
	TERM_BUS,
	TERM_KIND,
	TERM_VENDOR,
	TERM_PORT,
	TERM_IS,
	TERM_SPEED
} TermKind;

typedef struct
{
	TermKind  kind;
	gboolean  negate;
	gchar    *text;		/* lower case */
	gint      compare;	/* for a speed: -2 <, -1 <=, 0 =, 1 >=, 2 > */
	guint64   mbps;
} Term;

struct _BusbarQuery
{
	gint       ref_count;
	GPtrArray *terms;
};

G_DEFINE_BOXED_TYPE(BusbarQuery, busbar_query, busbar_query_ref, busbar_query_unref)

static const gchar * const states[] = { "slow", "problem", "removable", "connected", "off", "free", "hidden" };

static void
term_free(
	gpointer data
){
	Term *term = (Term *)data;

	g_free(term->text);
	g_free(term);
}

/* "<5g", ">=480m", "10gbps", "12" (Mbps). */
static gboolean
parse_speed(
	const gchar *text,
	Term        *term
){
	gchar *end;
	gdouble value;

	term->compare = 0;
	if (*text == '<' || *text == '>')
	{
		term->compare = *text == '<' ? -2 : 2;
		text++;
		if (*text == '=')
			term->compare /= 2;
	}
	if (*text == '=')
		text++;
	if (!g_ascii_isdigit(*text))
		return FALSE;
	value = g_ascii_strtod(text, &end);
	if (*end == 'g')
		value *= 1000.0;
	if (*end == 'g' || *end == 'm')
		end++;
	if (*end != '\0' && strcmp(end, "bps") != 0 && strcmp(end, "b/s") != 0)
		return FALSE;
	if (value > 1e9)
		return FALSE;
	term->mbps = (guint64)(value + 0.5);
	return TRUE;
}

static void
parse_term(
	BusbarQuery *self,
	const gchar *word
){
	static const struct { const gchar *key; TermKind kind; } keys[] =
	{
		{ "bus:", TERM_BUS }, { "kind:", TERM_KIND }, { "vendor:", TERM_VENDOR }, { "port:", TERM_PORT },
		{ "is:", TERM_IS }, { "speed:", TERM_SPEED }
	};
	const gchar *body = *word == '-' ? word + 1 : word;
	Term *term;
	guint i;

	term = g_new0(Term, 1);
	g_ptr_array_add(self->terms, term);
	for (i = 0; i < G_N_ELEMENTS(keys); i++)
	{
		const gchar *value;
		gboolean known = TRUE;

		if (!g_str_has_prefix(body, keys[i].key))
			continue;
		value = body + strlen(keys[i].key);
		if (keys[i].kind == TERM_SPEED)
			known = parse_speed(value, term);
		if (keys[i].kind == TERM_IS)
		{
			guint k;

			known = FALSE;
			for (k = 0; k < G_N_ELEMENTS(states); k++)
				known |= strcmp(value, states[k]) == 0;
		}
		if (*value == '\0' || !known)
			break;
		term->kind = keys[i].kind;
		term->negate = body != word;
		term->text = g_strdup(value);
		return;
	}
	term->kind = TERM_WORD;
	term->negate = body != word && *body != '\0';
	term->text = g_strdup(term->negate ? body : word);
}

/**
 * busbar_query_new:
 * @text: (nullable): what the user typed
 *
 * Every text is a query: what is not a key is a word to look for.
 *
 * Returns: (transfer full): the query
 */
BusbarQuery *
busbar_query_new(
	const gchar *text
){
	BusbarQuery *self;
	g_autofree gchar *low = g_utf8_strdown(text != NULL ? text : "", -1);
	g_auto(GStrv) words = g_strsplit_set(low, " \t\r\n", -1);
	guint i;

	self = g_new0(BusbarQuery, 1);
	self->ref_count = 1;
	self->terms = g_ptr_array_new_with_free_func(term_free);
	for (i = 0; words[i] != NULL; i++)
		if (*words[i] != '\0')
			parse_term(self, words[i]);
	return self;
}

/**
 * busbar_query_ref:
 * @self: a query
 *
 * Returns: (transfer full): @self
 */
BusbarQuery *
busbar_query_ref(
	BusbarQuery *self
){
	g_atomic_int_inc(&self->ref_count);
	return self;
}

/**
 * busbar_query_unref:
 * @self: (transfer full): a query
 */
void
busbar_query_unref(
	BusbarQuery *self
){
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_ptr_array_unref(self->terms);
	g_free(self);
}

/**
 * busbar_query_is_empty:
 * @self: a query
 *
 * Returns: whether it matches everything
 */
gboolean
busbar_query_is_empty(
	const BusbarQuery *self
){
	return self->terms->len == 0;
}

/* ── matching ────────────────────────────────────────────────────────── */

static void
add_text(
	GString     *hay,
	const gchar *text
){
	g_autofree gchar *low = text != NULL ? g_utf8_strdown(text, -1) : NULL;

	if (low != NULL)
		g_string_append_printf(hay, "%s\n", low);
}

static gboolean
starts(
	const gchar *text,
	const gchar *prefix
){
	return text != NULL && g_ascii_strncasecmp(text, prefix, strlen(prefix)) == 0;
}

static gboolean
contains(
	const gchar *text,
	const gchar *part
){
	g_autofree gchar *low = text != NULL ? g_utf8_strdown(text, -1) : NULL;

	return low != NULL && strstr(low, part) != NULL;
}

static gboolean
speed_matches(
	const Term        *term,
	const BusbarSpeed *speed
){
	guint64 mbps = busbar_speed_get_mbps(speed);

	/* a refresh rate is not a bandwidth */
	if (!busbar_speed_is_known(speed) || speed->kind == BUSBAR_SPEED_REFRESH)
		return FALSE;
	switch (term->compare)
	{
	case -2: return mbps < term->mbps;
	case -1: return mbps <= term->mbps;
	case 1:  return mbps >= term->mbps;
	case 2:  return mbps > term->mbps;
	default: return mbps == term->mbps;
	}
}

/**
 * busbar_query_matches_device:
 * @self: a query
 * @snapshot: the snapshot @device is in
 * @device: a device
 *
 * Returns: whether every part of the query matches
 */
gboolean
busbar_query_matches_device(
	const BusbarQuery    *self,
	const BusbarSnapshot *snapshot,
	const BusbarDevice   *device
){
	const BusbarPort *port = busbar_snapshot_get_port(snapshot, device->port);
	g_autoptr(GString) hay = NULL;
	guint i;

	for (i = 0; i < self->terms->len; i++)
	{
		const Term *term = (const Term *)g_ptr_array_index(self->terms, i);
		gboolean hit = FALSE;

		switch (term->kind)
		{
		case TERM_BUS:
			hit = starts(busbar_bus_get_label(device->bus), term->text);
			break;
		case TERM_KIND:
			hit = starts(busbar_kind_get_group(device->kind), term->text) || starts(busbar_kind_get_label(device->kind), term->text);
			break;
		case TERM_VENDOR:
		{
			g_autofree gchar *id = g_strdup_printf("%04x", device->vendor_id);

			hit = contains(device->maker, term->text) || strcmp(id, term->text) == 0;
			break;
		}
		case TERM_PORT:
			hit = port != NULL && contains(port->name, term->text);
			break;
		case TERM_SPEED:
			hit = speed_matches(term, &device->running);
			break;
		case TERM_IS:
			hit = strcmp(term->text, "slow") == 0 ? busbar_device_is_slow(device)
			    : strcmp(term->text, "problem") == 0 ? !device->has_driver
			    : strcmp(term->text, "removable") == 0 ? device->is_removable
			    : strcmp(term->text, "connected") == 0 ? device->is_connected
			    : strcmp(term->text, "off") == 0 ? !device->is_connected
			    : strcmp(term->text, "hidden") == 0 ? device->is_hidden : FALSE;
			break;
		case TERM_WORD:
		default:
			if (hay == NULL)
			{
				g_autofree gchar *ids = g_strdup_printf("%04x:%04x", device->vendor_id, device->product_id);
				guint k;

				hay = g_string_new(NULL);
				add_text(hay, device->name);
				add_text(hay, device->model);
				add_text(hay, device->maker);
				add_text(hay, device->bus_label);
				add_text(hay, device->handle);
				add_text(hay, device->driver);
				add_text(hay, busbar_bus_get_label(device->bus));
				add_text(hay, busbar_kind_get_label(device->kind));
				add_text(hay, busbar_kind_get_group(device->kind));
				add_text(hay, port != NULL ? port->name : NULL);
				add_text(hay, ids);
				for (k = 0; k < device->facts->len; k++)
				{
					const BusbarFact *fact = (const BusbarFact *)g_ptr_array_index(device->facts, k);

					/* a match would tell that a private value holds it */
					if (!fact->is_private)
						add_text(hay, fact->value);
				}
			}
			hit = strstr(hay->str, term->text) != NULL;
			break;
		}
		if (hit == term->negate)
			return FALSE;
	}
	return TRUE;
}

/**
 * busbar_query_matches_port:
 * @self: a query
 * @snapshot: the snapshot @port is in
 * @port: a port
 *
 * A port matches on its own values, or through a device on it.
 *
 * Returns: whether it matches
 */
gboolean
busbar_query_matches_port(
	const BusbarQuery    *self,
	const BusbarSnapshot *snapshot,
	const BusbarPort     *port
){
	gboolean all = TRUE;
	guint i;

	for (i = 0; i < self->terms->len && all; i++)
	{
		const Term *term = (const Term *)g_ptr_array_index(self->terms, i);
		gboolean hit = FALSE;

		if (term->kind == TERM_BUS)
			hit = starts(busbar_bus_get_label(port->bus), term->text);
		else if (term->kind == TERM_SPEED)
			hit = speed_matches(term, &port->capable);
		else if (term->kind == TERM_IS)
			hit = strcmp(term->text, "free") == 0 && port->is_free;
		else if (term->kind == TERM_WORD || term->kind == TERM_PORT)
			hit = contains(port->name, term->text) || contains(port->spec, term->text) ||
			      contains(busbar_placement_get_label(port->placement), term->text);
		all = hit != term->negate;
	}
	for (i = 0; i < snapshot->devices->len && !all; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(snapshot->devices, i);

		all = g_strcmp0(device->port, port->id) == 0 && busbar_query_matches_device(self, snapshot, device);
	}
	return all;
}

/**
 * busbar_query_matches_text:
 * @self: a query
 * @text: a line of something that is not a device, as a log entry
 *
 * Returns: whether every word is in @text; keys are not looked at
 */
gboolean
busbar_query_matches_text(
	const BusbarQuery *self,
	const gchar       *text
){
	guint i;

	for (i = 0; i < self->terms->len; i++)
	{
		const Term *term = (const Term *)g_ptr_array_index(self->terms, i);

		if (term->kind == TERM_WORD && contains(text, term->text) == term->negate)
			return FALSE;
	}
	return TRUE;
}

/**
 * busbar_query_get_help:
 *
 * Returns: (transfer none): the filter language, explained
 */
const gchar *
busbar_query_get_help(void)
{
	return "Words match anywhere in a device's name, maker, port or facts. Keys narrow by field:\n"
	       "\n"
	       "  bus:usb          the bus: system, memory, usb, pcie, storage, bluetooth, display, audio, network\n"
	       "  kind:storage     what it is: storage, input, audio, camera, network, mouse, keyboard...\n"
	       "  vendor:samsung   who made it, by name or by number (vendor:046d)\n"
	       "  port:2-1         the port it is on\n"
	       "  speed:<5g        the speed it runs at: <, <=, >, >= or none, with m or g\n"
	       "  is:slow          runs below its own best\n"
	       "  is:problem       has no driver\n"
	       "  is:removable     can be ejected\n"
	       "  is:free          a port with nothing in it (ports only)\n"
	       "  is:connected     is:off for paired devices that are away\n"
	       "  is:hidden        controllers and hubs, with --all\n"
	       "\n"
	       "A minus sign turns any of them around: -bus:bluetooth.\n";
}
