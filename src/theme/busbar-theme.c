/* busbar-theme.c - colour themes shared by every client and by reports
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A theme is one palette.  GTK gets it as named colours, the terminal as
 * RGB and a report as CSS.  The palettes and the names are lattice's, so
 * a theme file made for lattice works here: lines like
 * `@define-color window_bg_color #1e1e2e;`, or a JSON object with "name",
 * "variant" and "colors".  Nothing but the colours is read from either.
 */

#include "busbar.h"
#include "util/busbar-io-private.h"

#include <json-glib/json-glib.h>
#include <string.h>

#define MAX_THEME_FILE (256 * 1024)

struct _BusbarTheme
{
	GObject             parent_instance;
	gchar              *name;
	gchar              *label;
	BusbarThemeVariant  variant;
	gchar              *colors[BUSBAR_N_COLORS];
	gboolean            is_user;
};

G_DEFINE_FINAL_TYPE(BusbarTheme, busbar_theme, G_TYPE_OBJECT)

typedef struct
{
	const gchar        *name;
	const gchar        *label;
	BusbarThemeVariant  variant;
	const gchar        *colors[BUSBAR_N_COLORS];	/* in the order of BusbarColor */
} Palette;

static const Palette palettes[] =
{
	{ "system", "System", BUSBAR_THEME_SYSTEM, {
	  "#242424", "#ffffff", "#1e1e1e", "#303030", "#2e2e32", "#383838", "#383838", "#3584e4", "#ffffff",
	  "#78aeed", "#c01c28", "#26a269", "#cd9309", "#ff7b63", "#78aeed", "#1c71d8", "#ffffff", "#9a9a9a" } },
	{ "light", "Light", BUSBAR_THEME_LIGHT, {
	  "#fafafa", "#1e1e1e", "#ffffff", "#ebebeb", "#ebebed", "#ffffff", "#ffffff", "#3584e4", "#ffffff",
	  "#1c71d8", "#e01b24", "#1b8553", "#9c6e03", "#c01c28", "#1a5fb4", "#3584e4", "#ffffff", "#6e6e6e" } },
	{ "dark", "Dark", BUSBAR_THEME_DARK, {
	  "#242424", "#ffffff", "#1e1e1e", "#303030", "#2e2e32", "#383838", "#383838", "#3584e4", "#ffffff",
	  "#78aeed", "#c01c28", "#26a269", "#cd9309", "#ff7b63", "#78aeed", "#1c71d8", "#ffffff", "#9a9a9a" } },
	{ "catppuccin-mocha", "Catppuccin Mocha", BUSBAR_THEME_DARK, {
	  "#1e1e2e", "#cdd6f4", "#181825", "#11111b", "#181825", "#313244", "#313244", "#cba6f7", "#11111b",
	  "#cba6f7", "#f38ba8", "#a6e3a1", "#f9e2af", "#f38ba8", "#89b4fa", "#45475a", "#cdd6f4", "#7f849c" } },
	{ "catppuccin-latte", "Catppuccin Latte", BUSBAR_THEME_LIGHT, {
	  "#eff1f5", "#4c4f69", "#e6e9ef", "#dce0e8", "#e6e9ef", "#ccd0da", "#ccd0da", "#8839ef", "#eff1f5",
	  "#8839ef", "#d20f39", "#40a02b", "#df8e1d", "#d20f39", "#1e66f5", "#bcc0cc", "#4c4f69", "#8c8fa1" } },
	{ "gruvbox-dark", "Gruvbox Dark", BUSBAR_THEME_DARK, {
	  "#282828", "#ebdbb2", "#1d2021", "#32302f", "#1d2021", "#3c3836", "#3c3836", "#d79921", "#282828",
	  "#fabd2f", "#cc241d", "#98971a", "#d79921", "#fb4934", "#83a598", "#504945", "#ebdbb2", "#a89984" } },
	{ "nord", "Nord", BUSBAR_THEME_DARK, {
	  "#2e3440", "#eceff4", "#272c36", "#3b4252", "#2b303b", "#3b4252", "#3b4252", "#88c0d0", "#2e3440",
	  "#88c0d0", "#bf616a", "#a3be8c", "#ebcb8b", "#bf616a", "#81a1c1", "#434c5e", "#eceff4", "#8a93a6" } },
	{ "dracula", "Dracula", BUSBAR_THEME_DARK, {
	  "#282a36", "#f8f8f2", "#21222c", "#21222c", "#21222c", "#44475a", "#44475a", "#bd93f9", "#282a36",
	  "#bd93f9", "#ff5555", "#50fa7b", "#f1fa8c", "#ff5555", "#8be9fd", "#6272a4", "#f8f8f2", "#6272a4" } },
	{ "solarized-dark", "Solarized Dark", BUSBAR_THEME_DARK, {
	  "#002b36", "#93a1a1", "#073642", "#00212b", "#00212b", "#073642", "#073642", "#268bd2", "#fdf6e3",
	  "#268bd2", "#dc322f", "#859900", "#b58900", "#dc322f", "#2aa198", "#2aa198", "#002b36", "#657b83" } },
	{ "solarized-light", "Solarized Light", BUSBAR_THEME_LIGHT, {
	  "#fdf6e3", "#586e75", "#eee8d5", "#eee8d5", "#eee8d5", "#fdf6e3", "#fdf6e3", "#268bd2", "#fdf6e3",
	  "#268bd2", "#dc322f", "#859900", "#b58900", "#dc322f", "#2aa198", "#268bd2", "#fdf6e3", "#93a1a1" } },
	{ "tokyo-night", "Tokyo Night", BUSBAR_THEME_DARK, {
	  "#1a1b26", "#c0caf5", "#16161e", "#16161e", "#16161e", "#24283b", "#24283b", "#7aa2f7", "#1a1b26",
	  "#7aa2f7", "#f7768e", "#9ece6a", "#e0af68", "#f7768e", "#7dcfff", "#3d59a1", "#c0caf5", "#565f89" } },
	{ "christmas-dark", "Christmas Dark", BUSBAR_THEME_DARK, {
	  "#14221b", "#f4efe2", "#0e1813", "#10241a", "#111d17", "#1b2c23", "#1b2c23", "#1f7a4c", "#ffffff",
	  "#f2c46b", "#b8323c", "#6fd39a", "#e8a74a", "#ff7b74", "#f2c46b", "#1f7a4c", "#ffffff", "#8a9a8b" } },
	{ "christmas-light", "Christmas Light", BUSBAR_THEME_LIGHT, {
	  "#e1eee5", "#17251d", "#edf6f0", "#17603a", "#d4e5d9", "#fafdfb", "#f7fbf8", "#1a6e43", "#ffffff",
	  "#17663e", "#b8323c", "#17663e", "#80520a", "#b3262f", "#17663e", "#1a6e43", "#ffffff", "#586b5f" } },
};

/* What each colour is called in a theme file: libadwaita's names, then
 * busbar's own.  lattice's names for the same things are also read. */
static const gchar * const color_names[BUSBAR_N_COLORS] =
{
	"window_bg_color", "window_fg_color", "view_bg_color", "headerbar_bg_color", "sidebar_bg_color",
	"card_bg_color", "popover_bg_color", "accent_bg_color", "accent_fg_color", "accent_color",
	"destructive_bg_color", "success_color", "warning_color", "error_color", "busbar_link",
	"busbar_selection_bg", "busbar_selection_fg", "busbar_dim_fg"
};

static const struct
{
	const gchar *name;
	BusbarColor  color;
} aliases[] =
{
	{ "lattice_link", BUSBAR_COLOR_LINK }, { "lattice_dim_fg", BUSBAR_COLOR_DIM },
	{ "lattice_bubble_own_bg", BUSBAR_COLOR_SELECTION_BG }, { "lattice_bubble_own_fg", BUSBAR_COLOR_SELECTION_FG }
};

static BusbarTheme *
theme_new(
	const Palette *base,
	const gchar   *name,
	const gchar   *label
){
	BusbarTheme *self;
	guint i;

	self = (BusbarTheme *)g_object_new(BUSBAR_TYPE_THEME, NULL);
	self->name = g_strdup(name);
	self->label = g_strdup(label);
	self->variant = base->variant;
	for (i = 0; i < BUSBAR_N_COLORS; i++)
		self->colors[i] = g_strdup(base->colors[i]);
	return self;
}

static const Palette *
find_palette(
	const gchar *name
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(palettes); i++)
		if (g_strcmp0(palettes[i].name, name) == 0)
			return &palettes[i];
	return NULL;
}

/**
 * busbar_theme_get_builtin:
 * @name: (nullable): a built-in theme's name, or %NULL for "system"
 *
 * Returns: (transfer full) (nullable): the theme, %NULL when there is none
 */
BusbarTheme *
busbar_theme_get_builtin(
	const gchar *name
){
	const Palette *palette = find_palette(name != NULL ? name : "system");

	return palette != NULL ? theme_new(palette, palette->name, palette->label) : NULL;
}

/**
 * busbar_theme_list_builtin:
 *
 * Returns: (transfer full): a list of the built-in #BusbarTheme
 */
GListModel *
busbar_theme_list_builtin(void)
{
	GListStore *store = g_list_store_new(BUSBAR_TYPE_THEME);
	guint i;

	for (i = 0; i < G_N_ELEMENTS(palettes); i++)
	{
		g_autoptr(BusbarTheme) theme = busbar_theme_get_builtin(palettes[i].name);

		g_list_store_append(store, theme);
	}
	return G_LIST_MODEL(store);
}

/* ── theme files ─────────────────────────────────────────────────────── */

/* "#abc" or "#AABBCC" as "#aabbcc"; NULL for anything else. */
static gchar *
normal_hex(
	const gchar *text,
	gsize        length
){
	gchar out[8];
	guint i;

	if ((length != 4 && length != 7) || text[0] != '#')
		return NULL;
	for (i = 1; i < length; i++)
		if (!g_ascii_isxdigit(text[i]))
			return NULL;
	out[0] = '#';
	for (i = 0; i < 6; i++)
		out[i + 1] = g_ascii_tolower(length == 7 ? text[i + 1] : text[i / 2 + 1]);
	out[7] = '\0';
	return g_strdup(out);
}

/* Sets one colour by its name in a file; a name busbar does not use is
 * fine, a value that is no colour is not. */
static gboolean
set_color(
	BusbarTheme  *self,
	gboolean     *seen,
	const gchar  *name,
	const gchar  *value,
	gsize         length,
	GError      **error
){
	gchar *hex = normal_hex(value, length);
	guint i;

	if (hex == NULL)
	{
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "The colour of \"%.64s\" is not like #1e1e2e", name);
		return FALSE;
	}
	for (i = 0; i < BUSBAR_N_COLORS; i++)
		if (strcmp(name, color_names[i]) == 0)
			break;
	if (i == BUSBAR_N_COLORS)
	{
		guint k;

		for (k = 0; k < G_N_ELEMENTS(aliases); k++)
			if (strcmp(name, aliases[k].name) == 0)
				i = aliases[k].color;
	}
	if (i < BUSBAR_N_COLORS)
	{
		g_free(self->colors[i]);
		self->colors[i] = g_steal_pointer(&hex);
		seen[i] = TRUE;
	}
	g_free(hex);
	return TRUE;
}

static BusbarThemeVariant
variant_from_name(
	const gchar *name
){
	return g_strcmp0(name, "light") == 0 ? BUSBAR_THEME_LIGHT : BUSBAR_THEME_DARK;
}

static gboolean
read_json(
	BusbarTheme  *self,
	gboolean     *seen,
	const gchar  *text,
	GError      **error
){
	g_autoptr(JsonParser) parser = json_parser_new();
	g_autoptr(GList) members = NULL;
	JsonObject *root;
	JsonObject *colors;
	JsonNode *node;
	const gchar *label;
	GList *l;

	if (!json_parser_load_from_data(parser, text, -1, error))
		return FALSE;
	node = json_parser_get_root(parser);
	root = node != NULL && JSON_NODE_HOLDS_OBJECT(node) ? json_node_get_object(node) : NULL;
	node = root != NULL ? json_object_get_member(root, "colors") : NULL;
	if (node == NULL || !JSON_NODE_HOLDS_OBJECT(node))
	{
		g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "A theme needs an object called \"colors\"");
		return FALSE;
	}
	label = json_object_get_string_member_with_default(root, "name", NULL);
	if (label != NULL && *label != '\0')
	{
		g_free(self->label);
		self->label = g_utf8_substring(label, 0, MIN(g_utf8_strlen(label, -1), 64));
	}
	self->variant = variant_from_name(json_object_get_string_member_with_default(root, "variant", "dark"));
	colors = json_node_get_object(node);
	members = json_object_get_members(colors);
	for (l = members; l != NULL; l = l->next)
	{
		const gchar *value = json_object_get_string_member_with_default(colors, (const gchar *)l->data, "");

		if (!set_color(self, seen, (const gchar *)l->data, value, strlen(value), error))
			return FALSE;
	}
	return TRUE;
}

static gboolean
read_css(
	BusbarTheme  *self,
	gboolean     *seen,
	const gchar  *text,
	GError      **error
){
	const gchar *p;
	const gchar *label = strstr(text, "-theme: label=\"");

	/* an optional first line: lattice-theme: label="Nord" variant=dark */
	if (label != NULL && label < text + 64)
	{
		const gchar *from = strchr(label, '"') + 1;
		const gchar *end = strchr(from, '"');

		if (end != NULL && end - from <= 64)
		{
			g_free(self->label);
			self->label = g_strndup(from, (gsize)(end - from));
			if (g_str_has_prefix(end, "\" variant=light"))
				self->variant = BUSBAR_THEME_LIGHT;
		}
	}
	for (p = strstr(text, "@define-color"); p != NULL; p = strstr(p, "@define-color"))
	{
		g_autofree gchar *name = NULL;
		gsize n;

		p += strlen("@define-color");
		p += strspn(p, " \t");
		n = strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-");
		name = g_strndup(p, n);
		p += n;
		p += strspn(p, " \t");
		n = strcspn(p, "; \t\r\n");
		/* a colour worked out from another one is GTK's to read, not ours */
		if (*p == '#' && !set_color(self, seen, name, p, n, error))
			return FALSE;
	}
	return TRUE;
}

/**
 * busbar_theme_new_from_data:
 * @name: what to call it, usually the file's name without its ending
 * @text: a theme file, as JSON or as CSS
 * @error: return location for an error
 *
 * A colour the file leaves out comes from the light or the dark theme.
 *
 * Returns: (transfer full) (nullable): the theme
 */
BusbarTheme *
busbar_theme_new_from_data(
	const gchar  *name,
	const gchar  *text,
	GError      **error
){
	g_autoptr(BusbarTheme) self = NULL;
	gboolean seen[BUSBAR_N_COLORS] = { FALSE };
	gboolean is_json;
	const Palette *base;
	guint count = 0;
	guint i;

	g_return_val_if_fail(name != NULL && text != NULL, NULL);

	if (!g_utf8_validate(text, -1, NULL))
	{
		g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "The theme is not UTF-8 text");
		return NULL;
	}
	self = theme_new(find_palette("dark"), name, name);
	self->is_user = TRUE;
	is_json = text[strspn(text, " \t\r\n")] == '{';
	if (!(is_json ? read_json : read_css)(self, seen, text, error))
		return NULL;
	base = find_palette(self->variant == BUSBAR_THEME_LIGHT ? "light" : "dark");
	for (i = 0; i < BUSBAR_N_COLORS; i++)
	{
		count += seen[i];
		if (seen[i])
			continue;
		g_free(self->colors[i]);
		self->colors[i] = g_strdup(base->colors[i]);
	}
	if (count == 0)
	{
		g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "The theme sets no colour that busbar uses");
		return NULL;
	}
	return g_steal_pointer(&self);
}

/* On a worker: every theme file in a folder, after the built-in ones.  A
 * file with a built-in theme's name takes its place. */
static gpointer
list_themes(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const gchar *directory = (const gchar *)data;
	GListStore *store = G_LIST_STORE(busbar_theme_list_builtin());
	g_autoptr(GPtrArray) names = busbar_io_list(directory);
	guint i;

	(void)cancellable;
	(void)error;
	for (i = 0; i < names->len; i++)
	{
		const gchar *file = (const gchar *)g_ptr_array_index(names, i);
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *name = NULL;
		g_autoptr(BusbarTheme) theme = NULL;
		g_autoptr(GError) problem = NULL;
		guint k;

		if (!g_str_has_suffix(file, ".json") && !g_str_has_suffix(file, ".css"))
			continue;
		path = g_build_filename(directory, file, NULL);
		name = g_strndup(file, (gsize)(strrchr(file, '.') - file));
		text = busbar_io_read(path, MAX_THEME_FILE, NULL, &problem);
		theme = text != NULL ? busbar_theme_new_from_data(name, text, &problem) : NULL;
		if (theme == NULL)
		{
			g_message("Theme %s is left out: %s", path, problem->message);
			continue;
		}
		for (k = 0; k < g_list_model_get_n_items(G_LIST_MODEL(store)); k++)
		{
			g_autoptr(BusbarTheme) other = (BusbarTheme *)g_list_model_get_item(G_LIST_MODEL(store), k);

			if (strcmp(other->name, name) == 0)
				g_list_store_remove(store, k--);
		}
		g_list_store_append(store, theme);
	}
	return store;
}

/**
 * busbar_theme_list_async:
 * @directory: (nullable): where the user's themes are, or %NULL for
 *   `busbar/themes` in the user's configuration folder
 * @cancellable: (nullable): stops it
 * @callback: called when the list is ready
 * @user_data: for @callback
 *
 * Lists the built-in themes and the user's own.
 */
void
busbar_theme_list_async(
	const gchar         *directory,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	gchar *path;

	path = directory != NULL ? g_strdup(directory)
	                         : g_build_filename(g_get_user_config_dir(), "busbar", "themes", NULL);
	busbar_io_run_async("Themes", list_themes, path, g_free, g_object_unref, 5000, cancellable, callback, user_data);
}

/**
 * busbar_theme_list_finish:
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): a list of #BusbarTheme
 */
GListModel *
busbar_theme_list_finish(
	GAsyncResult  *result,
	GError       **error
){
	return (GListModel *)busbar_io_run_finish(result, error);
}

/* ── reading one ─────────────────────────────────────────────────────── */

/**
 * busbar_theme_get_name:
 * @self: a theme
 *
 * Returns: (transfer none): its name, as in the configuration
 */
const gchar *
busbar_theme_get_name(
	BusbarTheme *self
){
	g_return_val_if_fail(BUSBAR_IS_THEME(self), NULL);

	return self->name;
}

/**
 * busbar_theme_get_label:
 * @self: a theme
 *
 * Returns: (transfer none): its name for people
 */
const gchar *
busbar_theme_get_label(
	BusbarTheme *self
){
	g_return_val_if_fail(BUSBAR_IS_THEME(self), NULL);

	return self->label;
}

/**
 * busbar_theme_get_variant:
 * @self: a theme
 *
 * Returns: whether it is light or dark
 */
BusbarThemeVariant
busbar_theme_get_variant(
	BusbarTheme *self
){
	g_return_val_if_fail(BUSBAR_IS_THEME(self), BUSBAR_THEME_SYSTEM);

	return self->variant;
}

/**
 * busbar_theme_is_user_theme:
 * @self: a theme
 *
 * Returns: whether it came from a file of the user's
 */
gboolean
busbar_theme_is_user_theme(
	BusbarTheme *self
){
	g_return_val_if_fail(BUSBAR_IS_THEME(self), FALSE);

	return self->is_user;
}

/**
 * busbar_theme_get_color:
 * @self: a theme
 * @color: which colour
 *
 * Returns: (transfer none): the colour as "#rrggbb"
 */
const gchar *
busbar_theme_get_color(
	BusbarTheme *self,
	BusbarColor  color
){
	g_return_val_if_fail(BUSBAR_IS_THEME(self) && (guint)color < BUSBAR_N_COLORS, NULL);

	return self->colors[color];
}

/**
 * busbar_theme_get_rgb:
 * @self: a theme
 * @color: which colour
 * @red: (out): red
 * @green: (out): green
 * @blue: (out): blue
 */
void
busbar_theme_get_rgb(
	BusbarTheme *self,
	BusbarColor  color,
	guint8      *red,
	guint8      *green,
	guint8      *blue
){
	guint64 value;

	g_return_if_fail(BUSBAR_IS_THEME(self) && (guint)color < BUSBAR_N_COLORS);

	value = g_ascii_strtoull(self->colors[color] + 1, NULL, 16);
	*red = (guint8)(value >> 16);
	*green = (guint8)(value >> 8);
	*blue = (guint8)value;
}

/**
 * busbar_theme_get_gtk_css:
 * @self: a theme
 *
 * The palette as `@define-color` lines, for a toolkit that reads them.
 * The "system" theme sets only busbar's own names, from the toolkit's.
 *
 * Returns: (transfer full): CSS
 */
gchar *
busbar_theme_get_gtk_css(
	BusbarTheme *self
){
	/* text on a panel is the window's text */
	static const gchar * const same_as_text[] =
	{
		"view_fg_color", "headerbar_fg_color", "sidebar_fg_color", "secondary_sidebar_fg_color", "card_fg_color", "popover_fg_color", "dialog_fg_color"
	};
	GString *css;
	guint i;

	g_return_val_if_fail(BUSBAR_IS_THEME(self), NULL);

	if (self->variant == BUSBAR_THEME_SYSTEM)
		return g_strdup("@define-color busbar_link @accent_color;\n"
		                "@define-color busbar_selection_bg alpha(@accent_bg_color, 0.25);\n"
		                "@define-color busbar_selection_fg @window_fg_color;\n"
		                "@define-color busbar_dim_fg alpha(@window_fg_color, 0.6);\n");
	css = g_string_new(NULL);
	for (i = 0; i < BUSBAR_N_COLORS; i++)
		g_string_append_printf(css, "@define-color %s %s;\n", color_names[i], self->colors[i]);
	for (i = 0; i < G_N_ELEMENTS(same_as_text); i++)
		g_string_append_printf(css, "@define-color %s %s;\n", same_as_text[i], self->colors[BUSBAR_COLOR_WINDOW_FG]);
	g_string_append_printf(css, "@define-color dialog_bg_color %s;\n@define-color secondary_sidebar_bg_color %s;\n@define-color destructive_color %s;\n",
	                       self->colors[BUSBAR_COLOR_POPOVER_BG], self->colors[BUSBAR_COLOR_SIDEBAR_BG], self->colors[BUSBAR_COLOR_ERROR]);
	/* libadwaita mixes its own text colours from the backgrounds */
	g_string_append_printf(css, ":root { --accent-color: %s; --success-color: %s; --warning-color: %s; --error-color: %s; }\n",
	                       self->colors[BUSBAR_COLOR_ACCENT], self->colors[BUSBAR_COLOR_SUCCESS], self->colors[BUSBAR_COLOR_WARNING],
	                       self->colors[BUSBAR_COLOR_ERROR]);
	return g_string_free_and_steal(css);
}

/* ── the object ──────────────────────────────────────────────────────── */

static void
busbar_theme_finalize(
	GObject *object
){
	BusbarTheme *self = BUSBAR_THEME(object);
	guint i;

	g_free(self->name);
	g_free(self->label);
	for (i = 0; i < BUSBAR_N_COLORS; i++)
		g_free(self->colors[i]);
	G_OBJECT_CLASS(busbar_theme_parent_class)->finalize(object);
}

static void
busbar_theme_class_init(
	BusbarThemeClass *klass
){
	G_OBJECT_CLASS(klass)->finalize = busbar_theme_finalize;
}

static void
busbar_theme_init(
	BusbarTheme *self
){
	(void)self;
}
