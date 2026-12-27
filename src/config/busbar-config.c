/* busbar-config.c - the settings, from one table that also documents them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The table below is the only list of settings: the defaults, the checks,
 * `busbar config` and the preferences dialog all come from it.
 */

#include "busbar.h"
#include "config/busbar-config-private.h"
#include "util/busbar-io-private.h"

#include <string.h>
#include <yaml-glib.h>

#define MAX_YAML (1024 * 1024)

static const BusbarConfigKey keys[] =
{
	{ "general.backend", BUSBAR_CONFIG_TEXT, "cli", "cli|tui|gtk", 0, 0, "The client `busbar` starts without -b" },
	{ "general.theme", BUSBAR_CONFIG_TEXT, "system", NULL, 0, 0, "Colours; `busbar themes` lists them" },
	{ "general.refresh_seconds", BUSBAR_CONFIG_INT, "30", NULL, 0, 3600,
	  "How often an open client scans again on its own, for what announces no change; 0 for never" },
	{ "general.show_all", BUSBAR_CONFIG_BOOL, "false", NULL, 0, 0, "List hubs and controllers too" },
	{ "history.enabled", BUSBAR_CONFIG_BOOL, "true", NULL, 0, 0, "Keep a log of what is plugged in and out" },
	{ "history.days", BUSBAR_CONFIG_INT, "30", NULL, 1, 3650, "How long the log goes back" },
	{ "history.max_events", BUSBAR_CONFIG_INT, "5000", NULL, 100, 100000, "The most entries the log keeps" },
	{ "history.dropout_seconds", BUSBAR_CONFIG_INT, "60", NULL, 1, 600,
	  "A drive that is back within this time dropped out" },
	{ "notify.dropouts", BUSBAR_CONFIG_BOOL, "true", NULL, 0, 0, "Notify when a drive drops out" },
	{ "notify.slow_links", BUSBAR_CONFIG_BOOL, "true", NULL, 0, 0,
	  "Notify when something is plugged in and runs below its best" },
	{ "notify.connections", BUSBAR_CONFIG_BOOL, "false", NULL, 0, 0, "Notify of everything plugged in or out" },
	{ "fleet.folder", BUSBAR_CONFIG_TEXT, "", NULL, 0, 0, "A folder your computers share, for the fleet page; empty for none" },
	{ "fleet.publish", BUSBAR_CONFIG_BOOL, "true", NULL, 0, 0, "Put this computer's report in that folder" },
	{ "fleet.name", BUSBAR_CONFIG_TEXT, "", NULL, 0, 0, "This computer's name there; empty for its host name" },
	{ "search.url", BUSBAR_CONFIG_TEXT, "https://duckduckgo.com/?q=%s", NULL, 0, 0,
	  "Where to search for a device; %s is what is searched for" },
	{ "mcp.enabled", BUSBAR_CONFIG_BOOL, "false", NULL, 0, 0, "Let `busbar mcp` answer AI agents" }
};

struct _BusbarConfig
{
	GObject  parent_instance;
	gchar   *values[G_N_ELEMENTS(keys)];
};

G_DEFINE_FINAL_TYPE(BusbarConfig, busbar_config, G_TYPE_OBJECT)

/**
 * busbar_config_get_keys: (skip)
 * @n_keys: (out): how many there are
 *
 * Returns: (transfer none) (array length=n_keys): every setting there is
 */
const BusbarConfigKey *
busbar_config_get_keys(
	guint *n_keys
){
	*n_keys = G_N_ELEMENTS(keys);
	return keys;
}

static gint
find_key(
	const gchar *name
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(keys); i++)
		if (g_strcmp0(keys[i].name, name) == 0)
			return (gint)i;
	return -1;
}

/**
 * busbar_config_new:
 *
 * Returns: (transfer full): the settings, all at their defaults
 */
BusbarConfig *
busbar_config_new(void)
{
	return (BusbarConfig *)g_object_new(BUSBAR_TYPE_CONFIG, NULL);
}

/**
 * busbar_config_get_text:
 * @self: the settings
 * @name: a setting, as "general.theme"
 *
 * Returns: (transfer none): its value as text
 */
const gchar *
busbar_config_get_text(
	BusbarConfig *self,
	const gchar  *name
){
	gint i = find_key(name);

	g_return_val_if_fail(BUSBAR_IS_CONFIG(self) && i >= 0, NULL);

	return self->values[i];
}

/**
 * busbar_config_get_int:
 * @self: the settings
 * @name: a setting that is a number
 *
 * Returns: its value
 */
gint
busbar_config_get_int(
	BusbarConfig *self,
	const gchar  *name
){
	const gchar *text = busbar_config_get_text(self, name);

	return text != NULL ? (gint)g_ascii_strtoll(text, NULL, 10) : 0;
}

/**
 * busbar_config_get_bool:
 * @self: the settings
 * @name: a setting that is true or false
 *
 * Returns: its value
 */
gboolean
busbar_config_get_bool(
	BusbarConfig *self,
	const gchar  *name
){
	return g_strcmp0(busbar_config_get_text(self, name), "true") == 0;
}

/**
 * busbar_config_set:
 * @self: the settings
 * @name: a setting
 * @value: its new value
 * @error: return location for an error
 *
 * Checks and sets a value in memory.  busbar_app_configure_async() also
 * writes it to the file.
 *
 * Returns: whether there is such a setting and it takes @value
 */
gboolean
busbar_config_set(
	BusbarConfig  *self,
	const gchar   *name,
	const gchar   *value,
	GError       **error
){
	gint i = find_key(name);
	const BusbarConfigKey *key;
	g_autofree gchar *normal = NULL;

	g_return_val_if_fail(BUSBAR_IS_CONFIG(self) && value != NULL, FALSE);

	if (i < 0)
	{
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND, "There is no setting \"%s\"", name);
		return FALSE;
	}
	key = &keys[i];
	normal = g_strdup(value);
	g_strstrip(normal);
	if (key->kind == BUSBAR_CONFIG_BOOL)
	{
		gboolean yes = g_ascii_strcasecmp(normal, "true") == 0 || g_ascii_strcasecmp(normal, "yes") == 0 ||
		               g_ascii_strcasecmp(normal, "on") == 0;

		if (!yes && g_ascii_strcasecmp(normal, "false") != 0 && g_ascii_strcasecmp(normal, "no") != 0 &&
		    g_ascii_strcasecmp(normal, "off") != 0)
		{
			g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "%s is true or false, not \"%s\"", name, value);
			return FALSE;
		}
		g_free(normal);
		normal = g_strdup(yes ? "true" : "false");
	}
	if (key->kind == BUSBAR_CONFIG_INT)
	{
		gint64 number;

		if (!g_ascii_string_to_signed(normal, 10, key->least, key->most, &number, NULL))
		{
			g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "%s is a number from %d to %d, not \"%s\"", name, key->least,
			            key->most, value);
			return FALSE;
		}
	}
	if (key->choices != NULL)
	{
		g_auto(GStrv) choices = g_strsplit(key->choices, "|", -1);

		if (!g_strv_contains((const gchar * const *)choices, normal))
		{
			g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "%s is one of %s, not \"%s\"", name, key->choices, value);
			return FALSE;
		}
	}
	g_free(self->values[i]);
	self->values[i] = g_steal_pointer(&normal);
	return TRUE;
}

/**
 * busbar_config_to_yaml:
 * @self: the settings
 *
 * Returns: (transfer full): a whole configuration file with these values
 *   and a comment on each
 */
gchar *
busbar_config_to_yaml(
	BusbarConfig *self
){
	GString *out = g_string_new("# busbar's settings. `busbar config set KEY VALUE` changes one.\n");
	const gchar *section = "";
	guint i;

	g_return_val_if_fail(BUSBAR_IS_CONFIG(self), NULL);

	for (i = 0; i < G_N_ELEMENTS(keys); i++)
	{
		const gchar *dot = strchr(keys[i].name, '.');
		gsize n = (gsize)(dot - keys[i].name);

		if (strncmp(section, keys[i].name, n + 1) != 0)
			g_string_append_printf(out, "\n%.*s:\n", (gint)n, keys[i].name);
		section = keys[i].name;
		g_string_append_printf(out, "  # %s\n", keys[i].description);
		if (keys[i].kind == BUSBAR_CONFIG_TEXT)
		{
			g_autofree gchar *quoted = g_strescape(self->values[i], NULL);

			g_string_append_printf(out, "  %s: \"%s\"\n", dot + 1, quoted);
		}
		else
			g_string_append_printf(out, "  %s: %s\n", dot + 1, self->values[i]);
	}
	return g_string_free_and_steal(out);
}

/* ── files, on a worker ──────────────────────────────────────────────── */

/* The file's root mapping; NULL without an error when there is no file. */
static YamlNode *
read_yaml(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GError) problem = NULL;
	g_autofree gchar *text = busbar_io_read(path, MAX_YAML, NULL, &problem);
	g_autoptr(YamlParser) parser = NULL;
	YamlNode *root;

	if (text == NULL)
	{
		if (!g_error_matches(problem, G_FILE_ERROR, G_FILE_ERROR_NOENT))
			g_propagate_error(error, g_steal_pointer(&problem));
		return NULL;
	}
	parser = yaml_parser_new();
	/* kept, so that changing one value leaves the user's notes alone */
	yaml_parser_set_capture_comments(parser, TRUE);
	if (!yaml_parser_load_from_data(parser, text, -1, &problem))
	{
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "%s cannot be read: %s", path, problem->message);
		return NULL;
	}
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_is_null(root))
		return NULL;
	if (yaml_node_get_node_type(root) != YAML_NODE_MAPPING)
	{
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "%s does not hold \"name: value\" lines", path);
		return NULL;
	}
	return yaml_node_ref(root);
}

static YamlMapping *
get_section(
	YamlNode    *root,
	const gchar *name
){
	YamlNode *node = root != NULL ? yaml_mapping_get_member(yaml_node_get_mapping(root), name) : NULL;

	return node != NULL && yaml_node_get_node_type(node) == YAML_NODE_MAPPING ? yaml_node_get_mapping(node) : NULL;
}

/* A value the file does not have, or that makes no sense, is skipped with
 * a message: one typo must not take the other settings with it. */
gboolean
busbar_config_load_file(
	BusbarConfig  *self,
	const gchar   *path,
	GError       **error
){
	g_autoptr(GError) problem = NULL;
	g_autoptr(YamlNode) root = read_yaml(path, &problem);
	guint s;
	guint k;

	if (problem != NULL)
	{
		g_propagate_error(error, g_steal_pointer(&problem));
		return FALSE;
	}
	if (root == NULL)
		return TRUE;
	for (s = 0; s < yaml_mapping_get_size(yaml_node_get_mapping(root)); s++)
	{
		const gchar *section = yaml_mapping_get_key(yaml_node_get_mapping(root), s);
		YamlMapping *values = get_section(root, section);

		for (k = 0; values != NULL && k < yaml_mapping_get_size(values); k++)
		{
			g_autofree gchar *name = g_strdup_printf("%s.%s", section, yaml_mapping_get_key(values, k));
			YamlNode *node = yaml_mapping_get_value(values, k);
			const gchar *value = yaml_node_get_node_type(node) == YAML_NODE_SCALAR ? yaml_node_get_scalar(node) : NULL;
			g_autoptr(GError) wrong = NULL;

			if (!busbar_config_set(self, name, value != NULL ? value : "", &wrong))
				g_message("%s: %s", path, wrong->message);
		}
	}
	return TRUE;
}

/* A section's names and values, as text. */
GHashTable *
busbar_yaml_read_section(
	const gchar  *path,
	const gchar  *section,
	GError      **error
){
	g_autoptr(GError) problem = NULL;
	g_autoptr(YamlNode) root = read_yaml(path, &problem);
	YamlMapping *values = get_section(root, section);
	GHashTable *table;
	guint i;

	if (problem != NULL)
	{
		g_propagate_error(error, g_steal_pointer(&problem));
		return NULL;
	}
	table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	for (i = 0; values != NULL && i < yaml_mapping_get_size(values); i++)
	{
		YamlNode *node = yaml_mapping_get_value(values, i);
		const gchar *value = yaml_node_get_node_type(node) == YAML_NODE_SCALAR ? yaml_node_get_scalar(node) : NULL;

		if (value != NULL)
			g_hash_table_insert(table, g_strdup(yaml_mapping_get_key(values, i)), g_strdup(value));
	}
	return table;
}

/* Changes one value in a file and leaves the rest, comments included, as
 * it was.  NULL takes the value out. */
gboolean
busbar_yaml_set(
	const gchar       *path,
	const gchar       *section,
	const gchar       *key,
	const gchar       *value,
	BusbarConfigKind   kind,
	GError           **error
){
	static GMutex lock;	/* two changes at once must both survive */
	g_autoptr(GMutexLocker) locker = g_mutex_locker_new(&lock);
	g_autoptr(GError) problem = NULL;
	g_autoptr(YamlNode) root = read_yaml(path, &problem);
	g_autoptr(YamlGenerator) writer = NULL;
	g_autofree gchar *text = NULL;
	YamlMapping *values;

	/* a file that cannot be read is not overwritten */
	if (problem != NULL)
	{
		g_propagate_error(error, g_steal_pointer(&problem));
		return FALSE;
	}
	if (root == NULL)
	{
		g_autoptr(YamlMapping) empty = yaml_mapping_new();

		root = yaml_node_new_mapping(empty);
	}
	values = get_section(root, section);
	if (values == NULL)
	{
		g_autoptr(YamlMapping) empty = yaml_mapping_new();

		yaml_mapping_set_mapping_member(yaml_node_get_mapping(root), section, empty);
		values = get_section(root, section);
	}
	if (value == NULL)
		(void)yaml_mapping_remove_member(values, key);
	else if (kind == BUSBAR_CONFIG_BOOL)
		yaml_mapping_set_boolean_member(values, key, strcmp(value, "true") == 0);
	else if (kind == BUSBAR_CONFIG_INT)
		yaml_mapping_set_int_member(values, key, g_ascii_strtoll(value, NULL, 10));
	else
		yaml_mapping_set_string_member(values, key, value);
	writer = yaml_generator_new();
	yaml_generator_set_emit_comments(writer, TRUE);
	yaml_generator_set_root(writer, root);
	text = yaml_generator_to_data(writer, NULL, error);
	return text != NULL && busbar_io_write(path, text, -1, 0600, error);
}

/* ── the object ──────────────────────────────────────────────────────── */

static void
busbar_config_finalize(
	GObject *object
){
	BusbarConfig *self = BUSBAR_CONFIG(object);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(keys); i++)
		g_free(self->values[i]);
	G_OBJECT_CLASS(busbar_config_parent_class)->finalize(object);
}

static void
busbar_config_class_init(
	BusbarConfigClass *klass
){
	G_OBJECT_CLASS(klass)->finalize = busbar_config_finalize;
}

static void
busbar_config_init(
	BusbarConfig *self
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(keys); i++)
		self->values[i] = g_strdup(keys[i].standard);
}
