/* busbar-gtk-dialogs.c - the GTK client's questions, settings and lists
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-gtk-private.h"

#include <string.h>

/* What a dialog is about, for its callbacks: the device may no longer be
 * the chosen one when they come. */
typedef struct
{
	Gui       *gui;
	gchar     *device;
	GtkWidget *entry;
	GtkWidget *format;
	GtkWidget *whole;
	gchar     *path;
} Question;

static Question *
question_new(
	Gui         *gui,
	const gchar *device
){
	Question *question = g_new0(Question, 1);

	question->gui = gui;
	question->device = g_strdup(device);
	return question;
}

static void
question_free(
	Question *question
){
	g_free(question->device);
	g_free(question->path);
	g_free(question);
}

static void
report(
	Gui          *gui,
	gboolean      worked,
	const gchar  *done,
	const GError *error
){
	busbar_gtk_say(gui, worked ? done : error->message);
}

/* A dialog that asks, with "Cancel" and @yes. */
static AdwAlertDialog *
make_question(
	const gchar           *heading,
	const gchar           *body,
	const gchar           *yes,
	AdwResponseAppearance  appearance
){
	AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading, body));

	adw_alert_dialog_add_responses(dialog, "cancel", "Cancel", "yes", yes, NULL);
	adw_alert_dialog_set_response_appearance(dialog, "yes", appearance);
	adw_alert_dialog_set_default_response(dialog, "yes");
	adw_alert_dialog_set_close_response(dialog, "cancel");
	return dialog;
}

/* ── eject ───────────────────────────────────────────────────────────── */

static void
on_ejected(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_eject_finish(BUSBAR_APP(source), result, &error);

	report((Gui *)user_data, worked, "It can be unplugged", error);
}

static void
on_eject_answer(
	AdwAlertDialog *dialog,
	const gchar    *response,
	gpointer        user_data
){
	Question *question = (Question *)user_data;

	(void)dialog;
	if (strcmp(response, "yes") == 0)
		busbar_app_eject_async(question->gui->app, question->device, NULL, on_ejected, question->gui);
	question_free(question);
}

/*
 * busbar_gtk_do_eject:
 * @gui: the client
 *
 * Asks, then ejects the chosen drive.
 */
void
busbar_gtk_do_eject(
	Gui *gui
){
	const BusbarDevice *device = busbar_gtk_get_device(gui);
	AdwAlertDialog *dialog;
	g_autofree gchar *heading = NULL;

	if (device == NULL)
		return;
	if (!device->is_removable || device->block == NULL)
	{
		busbar_gtk_say(gui, "This is not a drive that can be ejected");
		return;
	}
	heading = g_strdup_printf("Eject %s?", device->name);
	dialog = make_question(heading, "It is unmounted and turned off, and can be unplugged then.", "Eject", ADW_RESPONSE_DESTRUCTIVE);
	/* Enter must not eject by accident */
	adw_alert_dialog_set_default_response(dialog, "cancel");
	g_signal_connect(dialog, "response", G_CALLBACK(on_eject_answer), question_new(gui, device->handle));
	adw_dialog_present(ADW_DIALOG(dialog), gui->window);
}

/* ── rename and place ────────────────────────────────────────────────── */

static void
on_renamed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_rename_finish(BUSBAR_APP(source), result, &error);

	report((Gui *)user_data, worked, "Renamed", error);
}

static void
on_rename_answer(
	AdwAlertDialog *dialog,
	const gchar    *response,
	gpointer        user_data
){
	Question *question = (Question *)user_data;

	(void)dialog;
	if (strcmp(response, "yes") == 0)
		busbar_app_rename_async(question->gui->app, question->device, gtk_editable_get_text(GTK_EDITABLE(question->entry)), NULL, on_renamed,
		                        question->gui);
	question_free(question);
}

/*
 * busbar_gtk_do_rename:
 * @gui: the client
 *
 * Asks for the chosen device's new name.
 */
void
busbar_gtk_do_rename(
	Gui *gui
){
	const BusbarDevice *device = busbar_gtk_get_device(gui);
	AdwAlertDialog *dialog;
	Question *question;

	if (device == NULL)
		return;
	question = question_new(gui, device->handle);
	dialog = make_question("Rename", NULL, "Rename", ADW_RESPONSE_SUGGESTED);
	adw_alert_dialog_format_body(dialog, "Leave it empty for its own name, %s.", device->model);
	question->entry = gtk_entry_new();
	gtk_editable_set_text(GTK_EDITABLE(question->entry), device->name);
	gtk_entry_set_activates_default(GTK_ENTRY(question->entry), TRUE);
	adw_alert_dialog_set_extra_child(dialog, question->entry);
	/* what one types replaces the name, not presses a button */
	adw_dialog_set_focus(ADW_DIALOG(dialog), question->entry);
	g_signal_connect(dialog, "response", G_CALLBACK(on_rename_answer), question);
	adw_dialog_present(ADW_DIALOG(dialog), gui->window);
}

static void
on_placed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_place_finish(BUSBAR_APP(source), result, &error);

	report((Gui *)user_data, worked, "Noted", error);
}

static void
on_place_answer(
	AdwAlertDialog *dialog,
	const gchar    *response,
	gpointer        user_data
){
	Question *question = (Question *)user_data;
	guint chosen = gtk_drop_down_get_selected(GTK_DROP_DOWN(question->entry));

	(void)dialog;
	/* the list has the places in the order of the enumeration */
	if (strcmp(response, "yes") == 0)
		busbar_app_place_async(question->gui->app, question->device, (BusbarPlacement)chosen, NULL, on_placed, question->gui);
	question_free(question);
}

/*
 * busbar_gtk_do_place:
 * @gui: the client
 *
 * Asks where the chosen device's port is.
 */
void
busbar_gtk_do_place(
	Gui *gui
){
	const BusbarDevice *device = busbar_gtk_get_device(gui);
	const gchar *places[BUSBAR_PLACEMENT_INTERNAL + 2];
	AdwAlertDialog *dialog;
	Question *question;
	guint i;

	if (device == NULL)
		return;
	places[BUSBAR_PLACEMENT_UNKNOWN] = "Let busbar find out";
	for (i = BUSBAR_PLACEMENT_BACK; i <= BUSBAR_PLACEMENT_INTERNAL; i++)
		places[i] = busbar_placement_get_label((BusbarPlacement)i);
	places[i] = NULL;
	question = question_new(gui, device->handle);
	dialog = make_question("Where is this port?", "It is kept for the port, whatever is in it.", "Save", ADW_RESPONSE_SUGGESTED);
	question->entry = gtk_drop_down_new_from_strings(places);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(question->entry), device->placement);
	adw_alert_dialog_set_extra_child(dialog, question->entry);
	adw_dialog_set_focus(ADW_DIALOG(dialog), question->entry);
	g_signal_connect(dialog, "response", G_CALLBACK(on_place_answer), question);
	adw_dialog_present(ADW_DIALOG(dialog), gui->window);
}

/* ── search ──────────────────────────────────────────────────────────── */

static void
on_opened(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;

	if (!gtk_uri_launcher_launch_finish(GTK_URI_LAUNCHER(source), result, &error))
		report((Gui *)user_data, FALSE, NULL, error);
}

/*
 * busbar_gtk_do_search:
 * @gui: the client
 *
 * Opens the browser to read about the chosen device.
 */
void
busbar_gtk_do_search(
	Gui *gui
){
	const BusbarDevice *device = busbar_gtk_get_device(gui);
	g_autoptr(GtkUriLauncher) launcher = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *uri = NULL;

	if (device == NULL)
		return;
	uri = busbar_app_get_search_uri(gui->app, device->handle, &error);
	if (uri == NULL)
	{
		report(gui, FALSE, NULL, error);
		return;
	}
	launcher = gtk_uri_launcher_new(uri);
	gtk_uri_launcher_launch(launcher, GTK_WINDOW(gui->window), NULL, on_opened, gui);
}

/* ── export ──────────────────────────────────────────────────────────── */

static void
on_written(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Question *question = (Question *)user_data;
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_output_write_finish(result, &error);
	g_autofree gchar *done = g_strconcat("Written to ", question->path, NULL);

	(void)source;
	report(question->gui, worked, done, error);
	question_free(question);
}

static void
on_file(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Question *question = (Question *)user_data;
	Gui *gui = question->gui;
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	BusbarRenderOptions render = { BUSBAR_FORMAT_HTML, 0, FALSE, NULL };
	g_autoptr(GFile) file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, NULL);
	g_autofree gchar *text = NULL;
	const gchar *dot;

	question->path = file != NULL ? g_file_get_path(file) : NULL;
	if (question->path == NULL)
	{
		question_free(question);
		return;
	}
	/* the name one typed wins over the format one chose */
	dot = strrchr(question->path, '.');
	if (dot == NULL || !busbar_format_from_name(dot + 1, &render.format))
		(void)busbar_format_from_name(question->device, &render.format);
	options.filter = gui->filter;
	options.show_all = gui->show_all;
	options.show_ids = gui->show_ids;
	render.theme = busbar_app_get_theme(gui->app);
	if (question->whole != NULL)
		text = busbar_report_render(busbar_app_get_state(gui->app), &options, &render);
	else
	{
		options.sort = gui->sort;
		text = busbar_page_render(gui->page, busbar_app_get_state(gui->app), &options, &render, NULL);
	}
	busbar_output_write_async(question->path, text, NULL, on_written, question);
}

static void
on_export_answer(
	AdwAlertDialog *dialog,
	const gchar    *response,
	gpointer        user_data
){
	Question *question = (Question *)user_data;
	Gui *gui = question->gui;
	g_autoptr(GtkFileDialog) files = NULL;
	g_autofree gchar *name = NULL;
	gboolean whole = adw_combo_row_get_selected(ADW_COMBO_ROW(question->whole)) == 0;

	(void)dialog;
	if (strcmp(response, "yes") != 0 || busbar_app_get_state(gui->app) == NULL)
	{
		question_free(question);
		return;
	}
	/* from here on the widgets are gone: @device holds the format's name,
	 * and @whole only says whether */
	question->device = g_strdup(busbar_format_get_name((BusbarFormat)adw_combo_row_get_selected(ADW_COMBO_ROW(question->format))));
	question->whole = whole ? gui->window : NULL;
	name = g_strdup_printf("busbar-%s.%s", whole ? "report" : busbar_page_get_name(gui->page),
	                       strcmp(question->device, "text") == 0 ? "txt" : question->device);
	files = gtk_file_dialog_new();
	gtk_file_dialog_set_initial_name(files, name);
	gtk_file_dialog_save(files, GTK_WINDOW(gui->window), NULL, on_file, question);
}

/*
 * busbar_gtk_do_export:
 * @gui: the client
 *
 * Asks what to write and as what, then where.
 */
void
busbar_gtk_do_export(
	Gui *gui
){
	static const gchar * const what[] = { "Every page", "This page", NULL };
	static const gchar * const formats[] = { "Text", "Markdown", "Org", "HTML", "JSON", "YAML", "CSV", NULL };
	g_autoptr(GtkStringList) whats = gtk_string_list_new(what);
	g_autoptr(GtkStringList) names = gtk_string_list_new(formats);
	AdwAlertDialog *dialog = make_question("Export a report", NULL, "Choose a file", ADW_RESPONSE_SUGGESTED);
	GtkWidget *list = gtk_list_box_new();
	Question *question = question_new(gui, NULL);

	question->whole = adw_combo_row_new();
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(question->whole), "What");
	adw_combo_row_set_model(ADW_COMBO_ROW(question->whole), G_LIST_MODEL(whats));
	question->format = adw_combo_row_new();
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(question->format), "Format");
	adw_combo_row_set_model(ADW_COMBO_ROW(question->format), G_LIST_MODEL(names));
	adw_combo_row_set_selected(ADW_COMBO_ROW(question->format), BUSBAR_FORMAT_HTML);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_widget_add_css_class(list, "boxed-list");
	gtk_list_box_append(GTK_LIST_BOX(list), question->whole);
	gtk_list_box_append(GTK_LIST_BOX(list), question->format);
	adw_alert_dialog_set_extra_child(dialog, list);
	g_signal_connect(dialog, "response", G_CALLBACK(on_export_answer), question);
	adw_dialog_present(ADW_DIALOG(dialog), gui->window);
}

/* ── settings ────────────────────────────────────────────────────────── */

static void
on_configured(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;

	if (!busbar_app_configure_finish(BUSBAR_APP(source), result, &error))
		report((Gui *)user_data, FALSE, NULL, error);
}

/* One function for every kind of row: the setting's name is on it. */
static void
save_setting(
	Gui         *gui,
	gpointer     row,
	const gchar *value
){
	const gchar *name = (const gchar *)g_object_get_data(G_OBJECT(row), "busbar-setting");

	if (strcmp(busbar_config_get_text(busbar_app_get_config(gui->app), name), value) != 0)
		busbar_app_configure_async(gui->app, name, value, NULL, on_configured, gui);
}

static void
on_switch(
	AdwSwitchRow *row,
	GParamSpec   *pspec,
	gpointer      user_data
){
	(void)pspec;
	save_setting((Gui *)user_data, row, adw_switch_row_get_active(row) ? "true" : "false");
}

static void
on_number(
	AdwSpinRow *row,
	GParamSpec *pspec,
	gpointer    user_data
){
	g_autofree gchar *value = g_strdup_printf("%d", (gint)adw_spin_row_get_value(row));

	(void)pspec;
	save_setting((Gui *)user_data, row, value);
}

static void
on_choice(
	AdwComboRow *row,
	GParamSpec  *pspec,
	gpointer     user_data
){
	GtkStringObject *item = GTK_STRING_OBJECT(adw_combo_row_get_selected_item(row));

	(void)pspec;
	if (item != NULL)
		save_setting((Gui *)user_data, row, gtk_string_object_get_string(item));
}

static void
on_text(
	AdwEntryRow *row,
	gpointer     user_data
){
	save_setting((Gui *)user_data, row, gtk_editable_get_text(GTK_EDITABLE(row)));
}

/* The row for one setting, by what it holds. */
static GtkWidget *
make_setting(
	Gui                   *gui,
	const BusbarConfigKey *key
){
	BusbarConfig *config = busbar_app_get_config(gui->app);
	const gchar *value = busbar_config_get_text(config, key->name);
	GtkWidget *row;

	if (key->kind == BUSBAR_CONFIG_BOOL)
	{
		row = adw_switch_row_new();
		adw_switch_row_set_active(ADW_SWITCH_ROW(row), busbar_config_get_bool(config, key->name));
		g_signal_connect(row, "notify::active", G_CALLBACK(on_switch), gui);
	}
	else if (key->kind == BUSBAR_CONFIG_INT)
	{
		row = adw_spin_row_new_with_range(key->least, key->most, 1);
		adw_spin_row_set_value(ADW_SPIN_ROW(row), busbar_config_get_int(config, key->name));
		g_signal_connect(row, "notify::value", G_CALLBACK(on_number), gui);
	}
	else if (key->choices != NULL)
	{
		g_auto(GStrv) choices = g_strsplit(key->choices, "|", -1);
		g_autoptr(GtkStringList) list = gtk_string_list_new((const gchar * const *)choices);
		guint i;

		row = adw_combo_row_new();
		adw_combo_row_set_model(ADW_COMBO_ROW(row), G_LIST_MODEL(list));
		for (i = 0; choices[i] != NULL; i++)
			if (strcmp(choices[i], value) == 0)
				adw_combo_row_set_selected(ADW_COMBO_ROW(row), i);
		g_signal_connect(row, "notify::selected", G_CALLBACK(on_choice), gui);
	}
	else
	{
		row = adw_entry_row_new();
		gtk_editable_set_text(GTK_EDITABLE(row), value);
		adw_entry_row_set_show_apply_button(ADW_ENTRY_ROW(row), TRUE);
		g_signal_connect(row, "apply", G_CALLBACK(on_text), gui);
	}
	g_object_set_data_full(G_OBJECT(row), "busbar-setting", g_strdup(key->name), g_free);
	adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), key->description);
	if (ADW_IS_ACTION_ROW(row))
	{
		adw_action_row_set_subtitle(ADW_ACTION_ROW(row), key->name);
		adw_action_row_set_title_lines(ADW_ACTION_ROW(row), 0);
	}
	else
		gtk_widget_set_tooltip_text(row, key->name);
	return row;
}

static void
on_swatch(
	GtkButton *button,
	gpointer   user_data
){
	Gui *gui = (Gui *)user_data;

	busbar_app_configure_async(gui->app, "general.theme", (const gchar *)g_object_get_data(G_OBJECT(button), "busbar-theme"), NULL, on_configured,
	                           gui);
}

/* A theme as a button in its own colours. */
static GtkWidget *
make_swatch(
	Gui         *gui,
	BusbarTheme *theme
){
	static const BusbarColor dots[] = { BUSBAR_COLOR_ACCENT, BUSBAR_COLOR_SUCCESS, BUSBAR_COLOR_WARNING, BUSBAR_COLOR_ERROR };
	gboolean is_system = busbar_theme_get_variant(theme) == BUSBAR_THEME_SYSTEM;
	GtkWidget *button = gtk_button_new();
	GtkWidget *label = gtk_label_new(NULL);
	g_autofree gchar *name = g_markup_escape_text(busbar_theme_get_label(theme), -1);
	GString *markup = g_string_new(NULL);
	guint i;

	if (is_system)
		g_string_append(markup, name);
	else
	{
		g_string_append_printf(markup, "<span foreground=\"%s\">%s</span>\n", busbar_theme_get_color(theme, BUSBAR_COLOR_WINDOW_FG), name);
		for (i = 0; i < G_N_ELEMENTS(dots); i++)
			g_string_append_printf(markup, "<span foreground=\"%s\">● </span>", busbar_theme_get_color(theme, dots[i]));
	}
	gtk_label_set_markup(GTK_LABEL(label), markup->str);
	gtk_label_set_xalign(GTK_LABEL(label), 0);
	gtk_button_set_child(GTK_BUTTON(button), label);
	gtk_widget_add_css_class(button, "swatch");
	if (!is_system)
	{
		g_autofree gchar *class_name = g_strdup_printf("swatch-%p", (gpointer)theme);
		g_autofree gchar *css = g_strdup_printf("button.%s { background: %s; }", class_name, busbar_theme_get_color(theme, BUSBAR_COLOR_WINDOW_BG));
		g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();

		gtk_css_provider_load_from_string(provider, css);
		gtk_widget_add_css_class(button, class_name);
		gtk_style_context_add_provider_for_display(gtk_widget_get_display(button), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_USER + 1);
		/* the display would keep it for good */
		g_object_set_data_full(G_OBJECT(button), "busbar-provider", g_object_ref(provider), g_object_unref);
	}
	g_object_set_data_full(G_OBJECT(button), "busbar-theme", g_strdup(busbar_theme_get_name(theme)), g_free);
	g_signal_connect(button, "clicked", G_CALLBACK(on_swatch), gui);
	g_string_free(markup, TRUE);
	return button;
}

static void
on_swatch_gone(
	GtkWidget *button,
	gpointer   unused
){
	GtkStyleProvider *provider = (GtkStyleProvider *)g_object_get_data(G_OBJECT(button), "busbar-provider");

	(void)unused;
	if (provider != NULL)
		gtk_style_context_remove_provider_for_display(gdk_display_get_default(), provider);
}

static void
show_settings(
	Gui         *gui,
	const gchar *first
){
	AdwDialog *dialog = adw_preferences_dialog_new();
	AdwPreferencesPage *page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
	AdwPreferencesPage *looks = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
	AdwPreferencesGroup *group = NULL;
	AdwPreferencesGroup *swatches = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
	GtkWidget *flow = gtk_flow_box_new();
	GListModel *themes = busbar_app_get_themes(gui->app);
	const BusbarConfigKey *keys;
	const gchar *section = "";
	guint n;
	guint i;

	keys = busbar_config_get_keys(&n);
	for (i = 0; i < n; i++)
	{
		const gchar *dot = strchr(keys[i].name, '.');

		if (strncmp(section, keys[i].name, (gsize)(dot - keys[i].name) + 1) != 0)
		{
			g_autofree gchar *title = g_strndup(keys[i].name, (gsize)(dot - keys[i].name));

			title[0] = g_ascii_toupper(title[0]);
			group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
			adw_preferences_group_set_title(group, strcmp(title, "Mcp") == 0 ? "MCP" : title);
			adw_preferences_page_add(page, group);
			section = keys[i].name;
		}
		/* it has a page of its own */
		if (strcmp(keys[i].name, "general.theme") != 0)
			adw_preferences_group_add(group, make_setting(gui, &keys[i]));
	}
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 6);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 6);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 3);
	for (i = 0; i < g_list_model_get_n_items(themes); i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(themes, i);
		GtkWidget *swatch = make_swatch(gui, theme);

		g_signal_connect(swatch, "destroy", G_CALLBACK(on_swatch_gone), NULL);
		gtk_flow_box_append(GTK_FLOW_BOX(flow), swatch);
		gtk_widget_set_focusable(gtk_widget_get_parent(swatch), FALSE);
	}
	adw_preferences_group_add(swatches, flow);
	adw_preferences_page_add(looks, swatches);
	adw_preferences_page_set_title(page, "Settings");
	adw_preferences_page_set_name(page, "settings");
	adw_preferences_page_set_icon_name(page, "emblem-system-symbolic");
	adw_preferences_page_set_title(looks, "Themes");
	adw_preferences_page_set_name(looks, "themes");
	adw_preferences_page_set_icon_name(looks, "applications-graphics-symbolic");
	adw_preferences_dialog_add(ADW_PREFERENCES_DIALOG(dialog), page);
	adw_preferences_dialog_add(ADW_PREFERENCES_DIALOG(dialog), looks);
	adw_preferences_dialog_set_visible_page_name(ADW_PREFERENCES_DIALOG(dialog), first);
	adw_dialog_present(dialog, gui->window);
}

/*
 * busbar_gtk_do_theme:
 * @gui: the client
 *
 * Shows the themes.
 */
void
busbar_gtk_do_theme(
	Gui *gui
){
	show_settings(gui, "themes");
}

/*
 * busbar_gtk_do_configure:
 * @gui: the client
 *
 * Shows the settings.
 */
void
busbar_gtk_do_configure(
	Gui *gui
){
	show_settings(gui, "settings");
}

/* ── go to anything ──────────────────────────────────────────────────── */

static gboolean
matches_palette(
	GtkListBoxRow *row,
	gpointer       user_data
){
	g_autofree gchar *wanted = g_utf8_casefold(gtk_editable_get_text(GTK_EDITABLE(user_data)), -1);
	g_autofree gchar *text = g_utf8_casefold(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)), -1);
	g_auto(GStrv) words = g_strsplit(wanted, " ", -1);
	guint i;

	for (i = 0; words[i] != NULL; i++)
		if (strstr(text, words[i]) == NULL)
			return FALSE;
	return TRUE;
}

static void
on_palette_row(
	GtkListBox    *list,
	GtkListBoxRow *row,
	gpointer       user_data
){
	Gui *gui = (Gui *)user_data;
	g_autofree gchar *action = g_strdup((const gchar *)g_object_get_data(G_OBJECT(row), "busbar-does"));
	g_autofree gchar *argument = g_strdup((const gchar *)g_object_get_data(G_OBJECT(row), "busbar-link"));

	adw_dialog_close(ADW_DIALOG(gtk_widget_get_ancestor(GTK_WIDGET(list), ADW_TYPE_DIALOG)));
	if (action == NULL)
		busbar_gtk_choose_device(gui, argument);
	else
		g_action_group_activate_action(G_ACTION_GROUP(gui->actions), action, argument != NULL ? g_variant_new_string(argument) : NULL);
}

static void
on_palette_typed(
	GtkSearchEntry *entry,
	gpointer        user_data
){
	(void)entry;
	gtk_list_box_invalidate_filter(GTK_LIST_BOX(user_data));
}

/* Enter takes the first that matches. */
static void
on_palette_enter(
	GtkSearchEntry *entry,
	gpointer        user_data
){
	GtkListBoxRow *row;
	gint i;

	for (i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(user_data), i)) != NULL; i++)
		if (matches_palette(row, entry))
		{
			gtk_widget_activate(GTK_WIDGET(row));
			return;
		}
}

static void
add_palette_row(
	GtkWidget   *list,
	const gchar *title,
	const gchar *kind,
	const gchar *icon,
	const gchar *action,
	const gchar *argument
){
	GtkWidget *row = adw_action_row_new();
	GtkWidget *what = gtk_label_new(kind);

	adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
	gtk_widget_add_css_class(what, "dim-label");
	adw_action_row_add_prefix(ADW_ACTION_ROW(row), gtk_image_new_from_icon_name(icon));
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), what);
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
	g_object_set_data_full(G_OBJECT(row), "busbar-does", g_strdup(action), g_free);
	g_object_set_data_full(G_OBJECT(row), "busbar-link", g_strdup(argument), g_free);
	gtk_list_box_append(GTK_LIST_BOX(list), row);
}

/*
 * busbar_gtk_show_palette:
 * @gui: the client
 *
 * One list of every page, action and device, to type into.
 */
void
busbar_gtk_show_palette(
	Gui *gui
){
	AdwDialog *dialog = adw_dialog_new();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	GtkWidget *entry = gtk_search_entry_new();
	GtkWidget *scroller = gtk_scrolled_window_new();
	GtkWidget *list = gtk_list_box_new();
	BusbarState *state = busbar_app_get_state(gui->app);
	guint i;

	for (i = 0; i < BUSBAR_N_PAGES; i++)
		if (i != BUSBAR_PAGE_DEVICE)
			add_palette_row(list, busbar_page_get_title((BusbarPage)i), "Page", busbar_page_get_icon_name((BusbarPage)i), "page",
			                busbar_page_get_name((BusbarPage)i));
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
		add_palette_row(list, busbar_action_get_label((BusbarAction)i), "Action", busbar_gtk_get_action((BusbarAction)i)->icon,
		                busbar_action_get_name((BusbarAction)i), NULL);
	for (i = 0; state != NULL && i < state->snapshot->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(state->snapshot->devices, i);

		if (gui->show_all || !device->is_hidden)
			add_palette_row(list, device->name, busbar_bus_get_label(device->bus), "drive-removable-media-usb-symbolic", NULL, device->handle);
	}
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_list_box_set_filter_func(GTK_LIST_BOX(list), matches_palette, entry, NULL);
	gtk_widget_add_css_class(list, "boxed-list");
	gtk_widget_set_valign(list, GTK_ALIGN_START);
	g_signal_connect(list, "row-activated", G_CALLBACK(on_palette_row), gui);
	g_signal_connect(entry, "search-changed", G_CALLBACK(on_palette_typed), list);
	g_signal_connect(entry, "activate", G_CALLBACK(on_palette_enter), list);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);
	gtk_widget_set_vexpand(scroller, TRUE);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_box_append(GTK_BOX(box), entry);
	gtk_box_append(GTK_BOX(box), scroller);
	adw_dialog_set_title(dialog, "Go to anything");
	adw_dialog_set_content_width(dialog, 480);
	adw_dialog_set_content_height(dialog, 520);
	adw_dialog_set_child(dialog, box);
	adw_dialog_set_focus(dialog, entry);
	adw_dialog_present(dialog, gui->window);
}

/* ── keys ────────────────────────────────────────────────────────────── */

static void
add_key(
	AdwPreferencesGroup *group,
	const gchar         *title,
	const gchar         *key
){
	GtkWidget *row = adw_action_row_new();
	GtkWidget *label;
	g_autofree gchar *text = NULL;
	guint value = 0;
	GdkModifierType modifiers = 0;

	(void)gtk_accelerator_parse(key, &value, &modifiers);
	text = gtk_accelerator_get_label(value, modifiers);
	label = gtk_label_new(text);
	gtk_widget_add_css_class(label, "dim-label");
	adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
	adw_action_row_add_suffix(ADW_ACTION_ROW(row), label);
	adw_preferences_group_add(group, row);
}

/*
 * busbar_gtk_show_help:
 * @gui: the client
 *
 * Lists the keys.
 */
void
busbar_gtk_show_help(
	Gui *gui
){
	AdwDialog *dialog = adw_preferences_dialog_new();
	AdwPreferencesPage *page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
	AdwPreferencesGroup *does = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
	AdwPreferencesGroup *moves = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
	guint i;

	add_key(moves, "Go to anything", "<Control>k");
	add_key(moves, "Filter", "<Control>f");
	add_key(moves, "The first page; others follow", "<Alt>1");
	add_key(moves, "Keys", "<Control>question");
	add_key(moves, "Quit", "<Control>q");
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
		add_key(does, busbar_action_get_label((BusbarAction)i), busbar_gtk_get_action((BusbarAction)i)->key);
	adw_preferences_page_add(page, moves);
	adw_preferences_page_add(page, does);
	adw_preferences_dialog_add(ADW_PREFERENCES_DIALOG(dialog), page);
	adw_dialog_set_title(dialog, "Keys");
	adw_dialog_present(dialog, gui->window);
}
