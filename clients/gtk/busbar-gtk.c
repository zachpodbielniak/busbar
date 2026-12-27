/* busbar-gtk.c - the GTK client: its window, and what follows the library
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Presentation only.  Pages come from the library as documents, and every
 * action is a call to BusbarApp.  Nothing here reads a file, asks a bus or
 * waits.
 */

#include "busbar-gtk-private.h"

#include <glib-unix.h>
#include <signal.h>
#include <string.h>

#define APP_ID "org.busbar.Client"

static const gchar style[] =
	".page { padding: 18px; }\n"
	".section { margin-top: 6px; }\n"
	".tile { padding: 12px 16px; }\n"
	".facts { padding: 14px 16px; }\n"
	".columns { padding: 0 13px; }\n"
	".columns button { padding: 2px 4px; margin: 0 -4px; min-height: 0; }\n"
	".table-row { min-height: 28px; padding: 3px 12px; }\n"
	".device-card > row { padding: 12px; }\n"
	".meter > trough, .meter > trough > progress { min-height: 4px; border-radius: 2px; }\n"
	".meter > trough { min-width: 70px; }\n"
	".meter.success > trough > progress { background: @success_color; }\n"
	".meter.warning > trough > progress { background: @warning_color; }\n"
	".meter.error > trough > progress { background: @error_color; }\n"
	".swatch { border-radius: 9px; padding: 10px; }\n"
	".pages .badge { font-size: smaller; font-weight: bold; }\n";

/* ── small pieces ────────────────────────────────────────────────────── */

/*
 * busbar_gtk_say:
 * @gui: the client
 * @text: a sentence
 *
 * Shows a message for a while.
 */
void
busbar_gtk_say(
	Gui         *gui,
	const gchar *text
){
	AdwToast *toast = adw_toast_new("");

	/* a device's name is no markup */
	adw_toast_set_use_markup(toast, FALSE);
	adw_toast_set_title(toast, text);
	adw_toast_overlay_add_toast(gui->toasts, toast);
}

/*
 * busbar_gtk_get_device:
 * @gui: the client
 *
 * Returns: (nullable): the chosen device; when there is none it was said
 */
const BusbarDevice *
busbar_gtk_get_device(
	Gui *gui
){
	BusbarState *state = busbar_app_get_state(gui->app);
	const BusbarDevice *device = state != NULL && gui->chosen != NULL ? busbar_snapshot_find_device(state->snapshot, gui->chosen, NULL) : NULL;

	if (device == NULL)
		busbar_gtk_say(gui, "Choose a device first");
	return device;
}

/* ── drawing ─────────────────────────────────────────────────────────── */

/* Puts @document into @where unless it shows the same already, so that a
 * scan that found nothing new moves nothing under the user's hands. */
static void
show_document(
	Gui                *gui,
	GtkScrolledWindow  *where,
	BusbarDocument     *document,
	gchar             **shown,
	const gchar        *look,
	gboolean            cards
){
	g_autofree gchar *text = busbar_document_to_text(document, 0, FALSE, NULL);
	g_autofree gchar *now = g_strconcat(look, "\n", text, NULL);
	GtkAdjustment *scroll = gtk_scrolled_window_get_vadjustment(where);
	gdouble at = 0;

	if (g_strcmp0(now, *shown) == 0)
		return;
	/* the same page, changed: stay where one was */
	if (*shown != NULL && g_str_has_prefix(*shown, look) && (*shown)[strlen(look)] == '\n')
		at = gtk_adjustment_get_value(scroll);
	g_free(*shown);
	*shown = g_steal_pointer(&now);
	gtk_scrolled_window_set_child(where, busbar_gtk_draw_document(gui, document, cards));
	gtk_adjustment_set_value(scroll, at);
}

static void
update_device(
	Gui *gui
){
	BusbarState *state = busbar_app_get_state(gui->app);
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	g_autoptr(BusbarDocument) document = NULL;
	const BusbarDevice *device;

	options.device = gui->chosen;
	options.show_ids = gui->show_ids;
	document = gui->chosen != NULL ? busbar_page_build(BUSBAR_PAGE_DEVICE, state, &options, NULL) : NULL;
	if (document == NULL)
	{
		/* none is chosen, or it was unplugged */
		g_clear_pointer(&gui->chosen, g_free);
		adw_overlay_split_view_set_show_sidebar(gui->device_split, FALSE);
		return;
	}
	device = busbar_snapshot_find_device(state->snapshot, gui->chosen, NULL);
	gtk_label_set_text(gui->device_title, device->name);
	gtk_widget_set_visible(gui->eject_button, device->is_removable && device->block != NULL);
	show_document(gui, gui->device_body, document, &gui->shown_device, gui->chosen, FALSE);
}

/*
 * busbar_gtk_update:
 * @gui: the client
 *
 * Shows the page from the newest state.
 */
void
busbar_gtk_update(
	Gui *gui
){
	BusbarState *state = busbar_app_get_state(gui->app);
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	g_autoptr(BusbarDocument) document = NULL;
	g_autofree gchar *look = NULL;
	g_autofree gchar *count = NULL;

	adw_window_title_set_title(gui->title, busbar_page_get_title(gui->page));
	if (state == NULL)
		return;
	options.filter = gui->filter;
	options.show_all = gui->show_all;
	options.show_ids = gui->show_ids;
	options.sort = gui->sort;
	document = busbar_page_build(gui->page, state, &options, NULL);
	if (document == NULL)
	{
		/* another page's column */
		g_clear_pointer(&gui->sort, g_free);
		options.sort = NULL;
		document = busbar_page_build(gui->page, state, &options, NULL);
	}
	look = g_strdup_printf("%d %d %s", (gint)gui->page, gui->cards, gui->sort != NULL ? gui->sort : "");
	show_document(gui, gui->body, document, &gui->shown, look, gui->cards);
	adw_window_title_set_subtitle(gui->title, state->snapshot->host != NULL ? state->snapshot->host : "");
	count = g_strdup_printf("%u", state->issues->len);
	gtk_label_set_text(gui->issue_count, count);
	gtk_widget_set_visible(GTK_WIDGET(gui->issue_count), state->issues->len > 0);
	update_device(gui);
}

/* ── moving about ────────────────────────────────────────────────────── */

/*
 * busbar_gtk_choose_device:
 * @gui: the client
 * @handle: a device's handle
 *
 * Shows a device beside the page.
 */
void
busbar_gtk_choose_device(
	Gui         *gui,
	const gchar *handle
){
	gchar *copy = g_strdup(handle);

	g_free(gui->chosen);
	gui->chosen = copy;
	adw_overlay_split_view_set_show_sidebar(gui->device_split, TRUE);
	update_device(gui);
}

/*
 * busbar_gtk_go_to_page:
 * @gui: the client
 * @page: a page
 *
 * Shows another page.  The device page is what is beside the others.
 */
void
busbar_gtk_go_to_page(
	Gui        *gui,
	BusbarPage  page
){
	GtkListBoxRow *row;
	gint i;

	if (page == BUSBAR_PAGE_DEVICE)
		page = BUSBAR_PAGE_DEVICES;
	gui->page = page;
	for (i = 0; (row = gtk_list_box_get_row_at_index(gui->page_list, i)) != NULL; i++)
		if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "busbar-page")) == (gint)page)
		{
			gtk_list_box_select_row(gui->page_list, row);
			/* Enter would go back to the page before */
			if (gtk_widget_get_focus_child(GTK_WIDGET(gui->page_list)) != NULL)
				gtk_widget_grab_focus(GTK_WIDGET(row));
		}
	busbar_gtk_update(gui);
}

/*
 * busbar_gtk_sort_by:
 * @gui: the client
 * @column: a column's name
 *
 * Sorts by a column; again, the other way round; and again, not at all.
 */
void
busbar_gtk_sort_by(
	Gui         *gui,
	const gchar *column
){
	gchar *next;

	if (gui->sort == NULL || strcmp(gui->sort + (*gui->sort == '-'), column) != 0)
		next = g_strdup(column);
	else
		next = *gui->sort == '-' ? NULL : g_strconcat("-", column, NULL);
	g_free(gui->sort);
	gui->sort = next;
	busbar_gtk_update(gui);
}

static void
on_page_row(
	GtkListBox    *list,
	GtkListBoxRow *row,
	gpointer       user_data
){
	Gui *gui = (Gui *)user_data;

	(void)list;
	busbar_gtk_go_to_page(gui, (BusbarPage)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "busbar-page")));
	if (adw_overlay_split_view_get_collapsed(gui->pages_split))
		adw_overlay_split_view_set_show_sidebar(gui->pages_split, FALSE);
}

static void
on_filter(
	GtkSearchEntry *entry,
	gpointer        user_data
){
	Gui *gui = (Gui *)user_data;
	const gchar *text = gtk_editable_get_text(GTK_EDITABLE(entry));

	g_free(gui->filter);
	gui->filter = *text != '\0' ? g_strdup(text) : NULL;
	busbar_gtk_update(gui);
}

/* ── actions ─────────────────────────────────────────────────────────── */

static void
on_scanned(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_refresh_finish(BUSBAR_APP(source), result, &error);

	busbar_gtk_say((Gui *)user_data, worked ? "Scanned" : error->message);
}

static void
do_scan(
	Gui *gui
){
	busbar_app_refresh_async(gui->app, NULL, on_scanned, gui);
}

/* In the order of the library's list.  test-gtk fails when one is
 * missing. */
static const GuiAction library_actions[BUSBAR_N_ACTIONS] =
{
	{ "<Control>r", "view-refresh-symbolic", do_scan },
	{ "<Control>e", "media-eject-symbolic", busbar_gtk_do_eject },
	{ "F2", "document-edit-symbolic", busbar_gtk_do_rename },
	{ "<Control>l", "mark-location-symbolic", busbar_gtk_do_place },
	{ "<Control>o", "system-search-symbolic", busbar_gtk_do_search },
	{ "<Control>s", "document-save-symbolic", busbar_gtk_do_export },
	{ "<Control>t", "applications-graphics-symbolic", busbar_gtk_do_theme },
	{ "<Control>comma", "emblem-system-symbolic", busbar_gtk_do_configure }
};

/*
 * busbar_gtk_get_action:
 * @action: an action
 *
 * Returns: how it is done here
 */
const GuiAction *
busbar_gtk_get_action(
	BusbarAction action
){
	return &library_actions[action];
}

static void
on_library_action(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	(void)parameter;
	/* one question at a time */
	if (adw_window_get_visible_dialog(ADW_WINDOW(((Gui *)user_data)->window)) != NULL)
		return;
	library_actions[GPOINTER_TO_INT(g_object_get_data(G_OBJECT(action), "busbar-action"))].run((Gui *)user_data);
}

static void
on_page_action(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	BusbarPage page;

	(void)action;
	if (busbar_page_from_name(g_variant_get_string(parameter, NULL), &page))
		busbar_gtk_go_to_page((Gui *)user_data, page);
}

/* A switch in the menu: each is a field of the client. */
static void
on_toggle(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	Gui *gui = (Gui *)user_data;
	const gchar *name = g_action_get_name(G_ACTION(action));
	gboolean *field = strcmp(name, "all") == 0 ? &gui->show_all : strcmp(name, "ids") == 0 ? &gui->show_ids : &gui->cards;

	(void)parameter;
	*field = !*field;
	g_simple_action_set_state(action, g_variant_new_boolean(*field));
	busbar_gtk_update(gui);
}

static void
on_filter_action(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	Gui *gui = (Gui *)user_data;

	(void)action;
	(void)parameter;
	gtk_search_bar_set_search_mode(gui->search_bar, TRUE);
	gtk_widget_grab_focus(GTK_WIDGET(gui->search_entry));
}

static void
on_palette_action(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	(void)action;
	(void)parameter;
	if (adw_window_get_visible_dialog(ADW_WINDOW(((Gui *)user_data)->window)) == NULL)
		busbar_gtk_show_palette((Gui *)user_data);
}

static void
on_help_action(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	(void)action;
	(void)parameter;
	if (adw_window_get_visible_dialog(ADW_WINDOW(((Gui *)user_data)->window)) == NULL)
		busbar_gtk_show_help((Gui *)user_data);
}

static void
on_quit_action(
	GSimpleAction *action,
	GVariant      *parameter,
	gpointer       user_data
){
	(void)action;
	(void)parameter;
	g_main_loop_quit(((Gui *)user_data)->loop);
}

static void
add_shortcut(
	GtkShortcutController *keys,
	const gchar           *key,
	const gchar           *action,
	const gchar           *argument
){
	GtkShortcut *shortcut = gtk_shortcut_new(gtk_shortcut_trigger_parse_string(key), gtk_named_action_new(action));

	if (argument != NULL)
		gtk_shortcut_set_arguments(shortcut, g_variant_new_string(argument));
	gtk_shortcut_controller_add_shortcut(keys, shortcut);
}

static void
add_actions(
	Gui *gui
){
	static const struct
	{
		const gchar *name;
		const gchar *key;
		void       (*run)(GSimpleAction *action, GVariant *parameter, gpointer user_data);
	} others[] =
	{
		{ "filter", "<Control>f", on_filter_action },
		{ "palette", "<Control>k", on_palette_action },
		{ "help", "<Control>question", on_help_action },
		{ "quit", "<Control>q", on_quit_action }
	};
	static const gchar * const toggles[] = { "all", "ids", "cards" };
	const gboolean values[] = { gui->show_all, gui->show_ids, gui->cards };
	GtkEventController *controller = gtk_shortcut_controller_new();
	GtkShortcutController *keys = GTK_SHORTCUT_CONTROLLER(controller);
	GSimpleAction *action;
	guint number = 1;
	guint i;

	gtk_shortcut_controller_set_scope(keys, GTK_SHORTCUT_SCOPE_LOCAL);
	gui->actions = g_simple_action_group_new();
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
	{
		g_autofree gchar *full = g_strconcat("win.", busbar_action_get_name((BusbarAction)i), NULL);

		/* one the library has and this list lacks */
		g_assert(library_actions[i].run != NULL);
		action = g_simple_action_new(busbar_action_get_name((BusbarAction)i), NULL);
		g_object_set_data(G_OBJECT(action), "busbar-action", GINT_TO_POINTER((gint)i));
		g_signal_connect(action, "activate", G_CALLBACK(on_library_action), gui);
		g_action_map_add_action(G_ACTION_MAP(gui->actions), G_ACTION(action));
		g_object_unref(action);
		add_shortcut(keys, library_actions[i].key, full, NULL);
	}
	for (i = 0; i < G_N_ELEMENTS(others); i++)
	{
		g_autofree gchar *full = g_strconcat("win.", others[i].name, NULL);

		action = g_simple_action_new(others[i].name, NULL);
		g_signal_connect(action, "activate", G_CALLBACK(others[i].run), gui);
		g_action_map_add_action(G_ACTION_MAP(gui->actions), G_ACTION(action));
		g_object_unref(action);
		add_shortcut(keys, others[i].key, full, NULL);
	}
	for (i = 0; i < G_N_ELEMENTS(toggles); i++)
	{
		action = g_simple_action_new_stateful(toggles[i], NULL, g_variant_new_boolean(values[i]));
		g_signal_connect(action, "activate", G_CALLBACK(on_toggle), gui);
		g_action_map_add_action(G_ACTION_MAP(gui->actions), G_ACTION(action));
		g_object_unref(action);
	}
	action = g_simple_action_new("page", G_VARIANT_TYPE_STRING);
	g_signal_connect(action, "activate", G_CALLBACK(on_page_action), gui);
	g_action_map_add_action(G_ACTION_MAP(gui->actions), G_ACTION(action));
	g_object_unref(action);
	for (i = 0; i < BUSBAR_N_PAGES; i++)
		if (i != BUSBAR_PAGE_DEVICE && number <= 10)
		{
			g_autofree gchar *key = g_strdup_printf("<Alt>%u", number++ % 10);

			add_shortcut(keys, key, "win.page", busbar_page_get_name((BusbarPage)i));
		}
	gtk_widget_insert_action_group(gui->window, "win", G_ACTION_GROUP(gui->actions));
	gtk_widget_add_controller(gui->window, controller);
}

/* ── the window ──────────────────────────────────────────────────────── */

static GtkWidget *
make_button(
	const gchar *icon,
	const gchar *hint,
	const gchar *action
){
	GtkWidget *button = gtk_button_new_from_icon_name(icon);

	gtk_widget_set_tooltip_text(button, hint);
	/* an icon says nothing to a screen reader */
	gtk_accessible_update_property(GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, hint, -1);
	gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
	return button;
}

static GtkWidget *
make_page_list(
	Gui *gui
){
	GtkWidget *bar = adw_toolbar_view_new();
	GtkWidget *header = adw_header_bar_new();
	GtkWidget *scroller = gtk_scrolled_window_new();
	guint i;

	adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), adw_window_title_new("busbar", ""));
	adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(bar), header);
	gui->page_list = GTK_LIST_BOX(gtk_list_box_new());
	gtk_widget_add_css_class(GTK_WIDGET(gui->page_list), "navigation-sidebar");
	gtk_widget_add_css_class(GTK_WIDGET(gui->page_list), "pages");
	for (i = 0; i < BUSBAR_N_PAGES; i++)
	{
		GtkWidget *row;
		GtkWidget *line;
		GtkWidget *label;

		if (i == BUSBAR_PAGE_DEVICE)
			continue;
		row = gtk_list_box_row_new();
		line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
		label = gtk_label_new(busbar_page_get_title((BusbarPage)i));
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_widget_set_hexpand(label, TRUE);
		gtk_box_append(GTK_BOX(line), gtk_image_new_from_icon_name(busbar_page_get_icon_name((BusbarPage)i)));
		gtk_box_append(GTK_BOX(line), label);
		if (i == BUSBAR_PAGE_ISSUES)
		{
			gui->issue_count = GTK_LABEL(gtk_label_new(NULL));
			gtk_widget_add_css_class(GTK_WIDGET(gui->issue_count), "badge");
			gtk_widget_add_css_class(GTK_WIDGET(gui->issue_count), "warning");
			gtk_box_append(GTK_BOX(line), GTK_WIDGET(gui->issue_count));
		}
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), line);
		gtk_widget_set_tooltip_text(row, busbar_page_get_description((BusbarPage)i));
		g_object_set_data(G_OBJECT(row), "busbar-page", GINT_TO_POINTER((gint)i));
		gtk_list_box_append(gui->page_list, row);
	}
	g_signal_connect(gui->page_list, "row-activated", G_CALLBACK(on_page_row), gui);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), GTK_WIDGET(gui->page_list));
	adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(bar), scroller);
	return bar;
}

static GtkWidget *
make_menu(void)
{
	static const BusbarAction in_menu[] = { BUSBAR_ACTION_EXPORT, BUSBAR_ACTION_THEME, BUSBAR_ACTION_CONFIGURE };
	g_autoptr(GMenu) menu = g_menu_new();
	g_autoptr(GMenu) shows = g_menu_new();
	g_autoptr(GMenu) does = g_menu_new();
	g_autoptr(GMenu) ends = g_menu_new();
	GtkWidget *button = gtk_menu_button_new();
	guint i;

	g_menu_append(shows, "Tables as cards", "win.cards");
	g_menu_append(shows, "Hubs and controllers", "win.all");
	g_menu_append(shows, "Serial numbers and addresses", "win.ids");
	for (i = 0; i < G_N_ELEMENTS(in_menu); i++)
	{
		g_autofree gchar *name = g_strconcat("win.", busbar_action_get_name(in_menu[i]), NULL);

		g_menu_append(does, busbar_action_get_label(in_menu[i]), name);
	}
	g_menu_append(ends, "Go to anything", "win.palette");
	g_menu_append(ends, "Keys", "win.help");
	g_menu_append_section(menu, "Show", G_MENU_MODEL(shows));
	g_menu_append_section(menu, NULL, G_MENU_MODEL(does));
	g_menu_append_section(menu, NULL, G_MENU_MODEL(ends));
	gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(button), G_MENU_MODEL(menu));
	gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(button), "open-menu-symbolic");
	gtk_widget_set_tooltip_text(button, "Menu");
	gtk_menu_button_set_primary(GTK_MENU_BUTTON(button), TRUE);
	return button;
}

static GtkWidget *
make_device_pane(
	Gui *gui
){
	static const BusbarAction buttons[] = { BUSBAR_ACTION_EJECT, BUSBAR_ACTION_RENAME, BUSBAR_ACTION_PLACE, BUSBAR_ACTION_SEARCH };
	GtkWidget *bar = adw_toolbar_view_new();
	GtkWidget *header = adw_header_bar_new();
	GtkWidget *close = gtk_toggle_button_new();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	guint i;

	adw_header_bar_set_show_title(ADW_HEADER_BAR(header), FALSE);
	gtk_button_set_icon_name(GTK_BUTTON(close), "go-next-symbolic");
	gtk_widget_set_tooltip_text(close, "Close");
	g_object_bind_property(gui->device_split, "show-sidebar", close, "active", G_BINDING_BIDIRECTIONAL | G_BINDING_SYNC_CREATE);
	adw_header_bar_pack_start(ADW_HEADER_BAR(header), close);
	adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(bar), header);

	gui->device_title = GTK_LABEL(gtk_label_new(NULL));
	gtk_label_set_xalign(gui->device_title, 0);
	gtk_label_set_wrap(gui->device_title, TRUE);
	gtk_widget_add_css_class(GTK_WIDGET(gui->device_title), "title-3");
	gtk_widget_set_margin_start(GTK_WIDGET(gui->device_title), 18);
	gtk_widget_set_margin_end(GTK_WIDGET(gui->device_title), 18);
	gtk_box_append(GTK_BOX(box), GTK_WIDGET(gui->device_title));
	gtk_widget_set_margin_start(row, 14);
	gtk_widget_set_margin_top(row, 6);
	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
	{
		g_autofree gchar *name = g_strconcat("win.", busbar_action_get_name(buttons[i]), NULL);
		GtkWidget *button = make_button(library_actions[buttons[i]].icon, busbar_action_get_label(buttons[i]), name);

		gtk_widget_add_css_class(button, "flat");
		if (buttons[i] == BUSBAR_ACTION_EJECT)
			gui->eject_button = button;
		gtk_box_append(GTK_BOX(row), button);
	}
	gtk_box_append(GTK_BOX(box), row);
	gui->device_body = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new());
	gtk_scrolled_window_set_policy(gui->device_body, GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_vexpand(GTK_WIDGET(gui->device_body), TRUE);
	gtk_box_append(GTK_BOX(box), GTK_WIDGET(gui->device_body));
	adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(bar), box);
	return bar;
}

static gboolean
on_close(
	GtkWindow *window,
	gpointer   user_data
){
	(void)window;
	g_main_loop_quit(((Gui *)user_data)->loop);
	return TRUE;
}

static void
make_window(
	Gui *gui
){
	GtkWidget *bar = adw_toolbar_view_new();
	GtkWidget *header = adw_header_bar_new();
	GtkWidget *pages_button = gtk_toggle_button_new();
	GtkWidget *waiting = adw_status_page_new();
	AdwBreakpoint *narrow;
	AdwBreakpoint *narrower;

	gui->window = adw_window_new();
	gtk_window_set_title(GTK_WINDOW(gui->window), "busbar");
	gtk_window_set_icon_name(GTK_WINDOW(gui->window), APP_ID);
	gtk_window_set_default_size(GTK_WINDOW(gui->window), 1280, 800);
	gtk_widget_set_size_request(gui->window, 360, 300);
	gui->pages_split = ADW_OVERLAY_SPLIT_VIEW(adw_overlay_split_view_new());
	gui->device_split = ADW_OVERLAY_SPLIT_VIEW(adw_overlay_split_view_new());
	gui->toasts = ADW_TOAST_OVERLAY(adw_toast_overlay_new());

	/* the bar over the page */
	gui->title = ADW_WINDOW_TITLE(adw_window_title_new("busbar", ""));
	adw_header_bar_set_title_widget(ADW_HEADER_BAR(header), GTK_WIDGET(gui->title));
	gtk_button_set_icon_name(GTK_BUTTON(pages_button), "sidebar-show-symbolic");
	gtk_widget_set_tooltip_text(pages_button, "Pages");
	g_object_bind_property(gui->pages_split, "show-sidebar", pages_button, "active", G_BINDING_BIDIRECTIONAL | G_BINDING_SYNC_CREATE);
	gui->spinner = adw_spinner_new();
	adw_header_bar_pack_start(ADW_HEADER_BAR(header), pages_button);
	adw_header_bar_pack_start(ADW_HEADER_BAR(header), make_button("view-refresh-symbolic", busbar_action_get_label(BUSBAR_ACTION_SCAN), "win.scan"));
	adw_header_bar_pack_start(ADW_HEADER_BAR(header), gui->spinner);
	adw_header_bar_pack_end(ADW_HEADER_BAR(header), make_menu());
	adw_header_bar_pack_end(ADW_HEADER_BAR(header), make_button("system-search-symbolic", "Filter", "win.filter"));
	adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(bar), header);

	/* the filter */
	gui->search_bar = GTK_SEARCH_BAR(gtk_search_bar_new());
	gui->search_entry = GTK_SEARCH_ENTRY(gtk_search_entry_new());
	gtk_search_entry_set_placeholder_text(gui->search_entry, "bus:usb is:slow -kind:audio");
	gtk_widget_set_hexpand(GTK_WIDGET(gui->search_entry), TRUE);
	gtk_widget_set_size_request(GTK_WIDGET(gui->search_entry), 280, -1);
	gtk_search_bar_set_child(gui->search_bar, GTK_WIDGET(gui->search_entry));
	gtk_search_bar_connect_entry(gui->search_bar, GTK_EDITABLE(gui->search_entry));
	gtk_search_bar_set_show_close_button(gui->search_bar, TRUE);
	g_signal_connect(gui->search_entry, "search-changed", G_CALLBACK(on_filter), gui);
	adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(bar), GTK_WIDGET(gui->search_bar));

	/* the page */
	adw_status_page_set_title(ADW_STATUS_PAGE(waiting), "Reading this computer…");
	gui->body = GTK_SCROLLED_WINDOW(gtk_scrolled_window_new());
	gtk_scrolled_window_set_child(gui->body, waiting);
	adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(bar), GTK_WIDGET(gui->body));

	adw_overlay_split_view_set_sidebar_position(gui->device_split, GTK_PACK_END);
	adw_overlay_split_view_set_min_sidebar_width(gui->device_split, 320);
	adw_overlay_split_view_set_max_sidebar_width(gui->device_split, 420);
	adw_overlay_split_view_set_sidebar_width_fraction(gui->device_split, 0.34);
	adw_overlay_split_view_set_show_sidebar(gui->device_split, FALSE);
	adw_overlay_split_view_set_content(gui->device_split, bar);
	adw_overlay_split_view_set_sidebar(gui->device_split, make_device_pane(gui));
	adw_overlay_split_view_set_max_sidebar_width(gui->pages_split, 220);
	adw_overlay_split_view_set_sidebar(gui->pages_split, make_page_list(gui));
	adw_overlay_split_view_set_content(gui->pages_split, GTK_WIDGET(gui->device_split));
	/* GTK drops every key while the focus is in something hidden, so a
	 * hidden side must not be able to have it */
	g_object_bind_property(gui->device_split, "show-sidebar", adw_overlay_split_view_get_sidebar(gui->device_split), "can-focus", G_BINDING_SYNC_CREATE);
	g_object_bind_property(gui->pages_split, "show-sidebar", adw_overlay_split_view_get_sidebar(gui->pages_split), "can-focus", G_BINDING_SYNC_CREATE);
	adw_toast_overlay_set_child(gui->toasts, GTK_WIDGET(gui->pages_split));
	adw_window_set_content(ADW_WINDOW(gui->window), GTK_WIDGET(gui->toasts));

	/* on a small window the sides lie over the page */
	narrow = adw_breakpoint_new(adw_breakpoint_condition_parse("max-width: 1100sp"));
	adw_breakpoint_add_setters(narrow, G_OBJECT(gui->device_split), "collapsed", TRUE, NULL);
	adw_window_add_breakpoint(ADW_WINDOW(gui->window), narrow);
	narrower = adw_breakpoint_new(adw_breakpoint_condition_parse("max-width: 700sp"));
	adw_breakpoint_add_setters(narrower, G_OBJECT(gui->device_split), "collapsed", TRUE, G_OBJECT(gui->pages_split), "collapsed", TRUE, NULL);
	adw_window_add_breakpoint(ADW_WINDOW(gui->window), narrower);
	g_signal_connect(gui->window, "close-request", G_CALLBACK(on_close), gui);
}

/* ── following the library ───────────────────────────────────────────── */

static void
apply_theme(
	Gui *gui
){
	BusbarTheme *theme = busbar_app_get_theme(gui->app);
	BusbarThemeVariant variant = busbar_theme_get_variant(theme);
	g_autofree gchar *css = busbar_theme_get_gtk_css(theme);
	g_autofree gchar *all = g_strconcat(css, style, NULL);

	adw_style_manager_set_color_scheme(adw_style_manager_get_default(),
	                                   variant == BUSBAR_THEME_LIGHT ? ADW_COLOR_SCHEME_FORCE_LIGHT
	                                   : variant == BUSBAR_THEME_DARK ? ADW_COLOR_SCHEME_FORCE_DARK : ADW_COLOR_SCHEME_DEFAULT);
	gtk_css_provider_load_from_string(gui->colors, all);
}

static void
on_changed(
	BusbarApp *app,
	gpointer   user_data
){
	(void)app;
	busbar_gtk_update((Gui *)user_data);
}

static void
on_theme(
	BusbarApp  *app,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)app;
	(void)pspec;
	apply_theme((Gui *)user_data);
}

static void
on_busy(
	BusbarApp  *app,
	GParamSpec *pspec,
	gpointer    user_data
){
	gboolean busy = FALSE;

	(void)pspec;
	g_object_get(app, "busy", &busy, NULL);
	gtk_widget_set_visible(((Gui *)user_data)->spinner, busy);
}

static void
on_event(
	BusbarApp         *app,
	const BusbarEvent *event,
	gpointer           user_data
){
	g_autofree gchar *text = g_strdup_printf("%s: %s", busbar_event_kind_get_label(event->kind), event->name);

	(void)app;
	busbar_gtk_say((Gui *)user_data, text);
}

static gboolean
on_ended(
	gpointer user_data
){
	g_main_loop_quit(((Gui *)user_data)->loop);
	return G_SOURCE_CONTINUE;
}

/**
 * busbar_gtk_run:
 * @app: a loaded app
 * @options: the parsed command line; its words are a page and a filter
 *
 * Returns: the program's exit status
 */
int
busbar_gtk_run(
	BusbarApp           *app,
	const ClientOptions *options
){
	Gui gui;
	guint terminate;
	guint interrupt;

	memset(&gui, 0, sizeof gui);
	gui.app = app;
	gui.options = options;
	if (!client_parse_page(options, &gui.page, &gui.chosen, &gui.filter))
		return EXIT_USAGE;
	/* Wayland takes the window's id from this */
	g_set_prgname(APP_ID);
	g_set_application_name("busbar");
	if (!gtk_init_check())
	{
		g_printerr("busbar: the GTK interface needs a display. `busbar -b tui` runs in a terminal.\n");
		return EXIT_USAGE;
	}
	adw_init();
	gui.show_all = options->show_all || busbar_config_get_bool(busbar_app_get_config(app), "general.show_all");
	gui.show_ids = options->show_ids;
	gui.sort = g_strdup(options->sort);
	gui.loop = g_main_loop_new(NULL, FALSE);
	gui.colors = gtk_css_provider_new();
	gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(gui.colors), GTK_STYLE_PROVIDER_PRIORITY_USER);
	apply_theme(&gui);
	make_window(&gui);
	add_actions(&gui);
	if (gui.filter != NULL)
	{
		gtk_editable_set_text(GTK_EDITABLE(gui.search_entry), gui.filter);
		gtk_search_bar_set_search_mode(gui.search_bar, TRUE);
	}
	busbar_gtk_go_to_page(&gui, gui.page);
	if (gui.chosen != NULL)
		adw_overlay_split_view_set_show_sidebar(gui.device_split, TRUE);
	g_signal_connect(app, "changed", G_CALLBACK(on_changed), &gui);
	g_signal_connect(app, "event", G_CALLBACK(on_event), &gui);
	g_signal_connect(app, "notify::theme", G_CALLBACK(on_theme), &gui);
	g_signal_connect(app, "notify::busy", G_CALLBACK(on_busy), &gui);
	terminate = g_unix_signal_add(SIGTERM, on_ended, &gui);
	interrupt = g_unix_signal_add(SIGINT, on_ended, &gui);
	gtk_widget_grab_focus(GTK_WIDGET(gtk_list_box_get_selected_row(gui.page_list)));
	gtk_window_present(GTK_WINDOW(gui.window));
	busbar_app_start_watching(app);
	g_main_loop_run(gui.loop);

	busbar_app_stop_watching(app);
	g_signal_handlers_disconnect_by_data(app, &gui);
	g_source_remove(terminate);
	g_source_remove(interrupt);
	gtk_window_destroy(GTK_WINDOW(gui.window));
	g_object_unref(gui.actions);
	g_object_unref(gui.colors);
	g_main_loop_unref(gui.loop);
	g_free(gui.chosen);
	g_free(gui.filter);
	g_free(gui.sort);
	g_free(gui.shown);
	g_free(gui.shown_device);
	return EXIT_DONE;
}
