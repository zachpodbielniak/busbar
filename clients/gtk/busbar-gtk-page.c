/* busbar-gtk-page.c - turns a document of the library's into widgets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One drawing for each kind of block, and so none for a page: a page added
 * to the library is in this client without a change here.
 */

#include "busbar-gtk-private.h"

#include <string.h>

#define CELL(row, i) ((const BusbarCell *)g_ptr_array_index((row)->cells, (i)))
#define ROW(block, i) ((const BusbarRow *)g_ptr_array_index((block)->rows, (i)))

/* Each row is a handful of widgets.  A log has thousands of rows, and
 * nobody reads them at once. */
#define ROWS_AT_ONCE 200

static const gchar *
tone_class(
	BusbarTone tone
){
	static const gchar * const classes[] = { "tone-normal", "dim-label", "accent", "success", "warning", "error" };

	return classes[tone];
}

/* @text is never read as markup. */
static GtkWidget *
make_label(
	const gchar *text,
	BusbarTone   tone,
	const gchar *style
){
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0);
	gtk_widget_add_css_class(label, tone_class(tone));
	if (style != NULL)
		gtk_widget_add_css_class(label, style);
	return label;
}

/* ── opening a device ────────────────────────────────────────────────── */

static void
on_row_activated(
	GtkListBox    *list,
	GtkListBoxRow *row,
	gpointer       user_data
){
	const gchar *link = (const gchar *)g_object_get_data(G_OBJECT(row), "busbar-link");

	(void)list;
	if (link != NULL)
		busbar_gtk_choose_device((Gui *)user_data, link);
}

/* The menu of what can be done to the device under the pointer. */
static void
on_row_menu(
	GtkGestureClick *click,
	gint             n_press,
	gdouble          x,
	gdouble          y,
	gpointer         user_data
){
	Gui *gui = (Gui *)user_data;
	GtkWidget *row = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(click));
	g_autoptr(GMenu) menu = g_menu_new();
	GdkRectangle at;
	GtkWidget *popover;
	guint i;

	(void)n_press;
	busbar_gtk_choose_device(gui, (const gchar *)g_object_get_data(G_OBJECT(row), "busbar-link"));
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
	{
		g_autofree gchar *name = g_strconcat("win.", busbar_action_get_name((BusbarAction)i), NULL);

		if (busbar_action_needs_device((BusbarAction)i))
			g_menu_append(menu, busbar_action_get_label((BusbarAction)i), name);
	}
	popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
	gtk_widget_set_parent(popover, row);
	gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
	at.x = (gint)x;
	at.y = (gint)y;
	at.width = 1;
	at.height = 1;
	gtk_popover_set_pointing_to(GTK_POPOVER(popover), &at);
	/* it belongs to the row, which outlives it */
	g_signal_connect_swapped(row, "destroy", G_CALLBACK(gtk_widget_unparent), popover);
	gtk_popover_popup(GTK_POPOVER(popover));
}

static void
set_link(
	Gui         *gui,
	GtkWidget   *row,
	const gchar *link
){
	GtkGesture *click;

	if (link == NULL)
		return;
	g_object_set_data_full(G_OBJECT(row), "busbar-link", g_strdup(link), g_free);
	click = gtk_gesture_click_new();
	gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
	g_signal_connect(click, "pressed", G_CALLBACK(on_row_menu), gui);
	gtk_widget_add_controller(row, GTK_EVENT_CONTROLLER(click));
}

/* ── blocks ──────────────────────────────────────────────────────────── */

static GtkWidget *
draw_tiles(
	const BusbarBlock *block
){
	GtkWidget *flow = gtk_flow_box_new();
	guint i;

	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), MAX(block->rows->len, 1));
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 12);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 12);
	for (i = 0; i < block->rows->len; i++)
	{
		GtkWidget *tile = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
		GtkWidget *label = make_label(CELL(ROW(block, i), 1)->text, BUSBAR_TONE_DIM, NULL);

		gtk_widget_add_css_class(tile, "card");
		gtk_widget_add_css_class(tile, "tile");
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_box_append(GTK_BOX(tile), make_label(CELL(ROW(block, i), 0)->text, CELL(ROW(block, i), 0)->tone, "title-1"));
		gtk_box_append(GTK_BOX(tile), label);
		gtk_flow_box_append(GTK_FLOW_BOX(flow), tile);
		gtk_widget_set_focusable(gtk_widget_get_parent(tile), FALSE);
	}
	return flow;
}

static GtkWidget *
draw_facts(
	const BusbarBlock *block
){
	GtkWidget *grid = gtk_grid_new();
	guint i;

	gtk_widget_add_css_class(grid, "card");
	gtk_widget_add_css_class(grid, "facts");
	gtk_grid_set_column_spacing(GTK_GRID(grid), 18);
	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	for (i = 0; i < block->rows->len; i++)
	{
		GtkWidget *name = make_label(CELL(ROW(block, i), 0)->text, BUSBAR_TONE_DIM, NULL);
		GtkWidget *value = make_label(CELL(ROW(block, i), 1)->text, CELL(ROW(block, i), 1)->tone, NULL);

		gtk_widget_set_valign(name, GTK_ALIGN_START);
		gtk_label_set_wrap(GTK_LABEL(value), TRUE);
		gtk_label_set_wrap_mode(GTK_LABEL(value), PANGO_WRAP_WORD_CHAR);
		gtk_label_set_selectable(GTK_LABEL(value), TRUE);
		gtk_widget_set_hexpand(value, TRUE);
		gtk_grid_attach(GTK_GRID(grid), name, 0, (gint)i, 1, 1);
		gtk_grid_attach(GTK_GRID(grid), value, 1, (gint)i, 1, 1);
	}
	return grid;
}

static GtkWidget *
draw_list(
	Gui               *gui,
	const BusbarBlock *block
){
	GtkWidget *list = gtk_list_box_new();
	guint i;

	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_widget_add_css_class(list, "boxed-list");
	g_signal_connect(list, "row-activated", G_CALLBACK(on_row_activated), gui);
	for (i = 0; i < block->rows->len; i++)
	{
		const BusbarRow *row = ROW(block, i);
		BusbarTone tone = CELL(row, 0)->tone;
		GtkWidget *line = adw_action_row_new();
		GtkWidget *icon = gtk_image_new_from_icon_name(tone == BUSBAR_TONE_BAD ? "dialog-error-symbolic"
		                                              : tone == BUSBAR_TONE_WARNING ? "dialog-warning-symbolic"
		                                              : tone == BUSBAR_TONE_GOOD ? "emblem-ok-symbolic" : "dialog-information-symbolic");

		adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(line), FALSE);
		adw_preferences_row_set_title(ADW_PREFERENCES_ROW(line), CELL(row, 0)->text);
		adw_action_row_set_title_lines(ADW_ACTION_ROW(line), 0);
		adw_action_row_set_subtitle_lines(ADW_ACTION_ROW(line), 0);
		if (row->cells->len > 1)
			adw_action_row_set_subtitle(ADW_ACTION_ROW(line), CELL(row, 1)->text);
		gtk_widget_add_css_class(icon, tone_class(tone));
		adw_action_row_add_prefix(ADW_ACTION_ROW(line), icon);
		if (row->link != NULL)
			adw_action_row_add_suffix(ADW_ACTION_ROW(line), gtk_image_new_from_icon_name("go-next-symbolic"));
		gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(line), row->link != NULL);
		set_link(gui, line, row->link);
		gtk_list_box_append(GTK_LIST_BOX(list), line);
	}
	return list;
}

/* A cell's text, over a bar where it says how much of the link is used. */
static GtkWidget *
draw_cell(
	const BusbarCell *cell,
	gboolean          is_name
){
	GtkWidget *label = make_label(cell->text, cell->tone, NULL);
	GtkWidget *box;
	GtkWidget *bar;

	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(label), is_name ? 14 : 5);
	/* the whole of what may be cut */
	gtk_widget_set_tooltip_text(label, cell->text);
	if (cell->meter < 0)
		return label;
	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	bar = gtk_progress_bar_new();
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), CLAMP(cell->meter, 0, 1));
	gtk_widget_add_css_class(bar, "meter");
	gtk_widget_add_css_class(bar, tone_class(cell->tone));
	gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
	gtk_box_append(GTK_BOX(box), label);
	gtk_box_append(GTK_BOX(box), bar);
	return box;
}

static void
on_column(
	GtkButton *button,
	gpointer   user_data
){
	busbar_gtk_sort_by((Gui *)user_data, (const gchar *)g_object_get_data(G_OBJECT(button), "busbar-column"));
}

/* The names of the columns; a click sorts. */
static GtkWidget *
draw_columns(
	Gui               *gui,
	const BusbarBlock *block,
	GPtrArray         *groups
){
	GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	guint i;

	gtk_widget_add_css_class(line, "columns");
	for (i = 0; i < block->columns->len; i++)
	{
		const gchar *column = (const gchar *)g_ptr_array_index(block->columns, i);
		const gchar *sorted = gui->sort != NULL ? gui->sort + (*gui->sort == '-') : NULL;
		GtkWidget *cell;

		if (gui->page == BUSBAR_PAGE_TREE)
			cell = make_label(column, BUSBAR_TONE_DIM, "caption-heading");
		else
		{
			g_autofree gchar *text = g_strdup_printf("%s%s", column, g_strcmp0(sorted, column) != 0 ? "" : *gui->sort == '-' ? " ↓" : " ↑");

			cell = gtk_button_new();
			gtk_button_set_child(GTK_BUTTON(cell), make_label(text, BUSBAR_TONE_DIM, "caption-heading"));
			gtk_widget_add_css_class(cell, "flat");
			gtk_widget_set_tooltip_text(cell, "Sort by this");
			g_object_set_data_full(G_OBJECT(cell), "busbar-column", g_strdup(column), g_free);
			g_signal_connect(cell, "clicked", G_CALLBACK(on_column), gui);
		}
		gtk_widget_set_hexpand(cell, i == 0);
		gtk_size_group_add_widget((GtkSizeGroup *)g_ptr_array_index(groups, i), cell);
		gtk_box_append(GTK_BOX(line), cell);
	}
	return line;
}

static GtkWidget *
draw_table_row(
	Gui             *gui,
	const BusbarRow *row,
	GPtrArray       *groups
){
	GtkWidget *item = gtk_list_box_row_new();
	GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	guint i;

	gtk_widget_add_css_class(line, "table-row");
	for (i = 0; i < row->cells->len && i < groups->len; i++)
	{
		GtkWidget *cell = draw_cell(CELL(row, i), i == 0);

		gtk_widget_set_hexpand(cell, i == 0);
		gtk_size_group_add_widget((GtkSizeGroup *)g_ptr_array_index(groups, i), cell);
		gtk_box_append(GTK_BOX(line), cell);
	}
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), line);
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(item), row->link != NULL);
	set_link(gui, item, row->link);
	return item;
}

/* The same row as a card: its name, its speed with a bar, and the rest. */
static GtkWidget *
draw_card(
	Gui               *gui,
	const BusbarBlock *block,
	const BusbarRow   *row
){
	GtkWidget *item = gtk_list_box_row_new();
	GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	GtkWidget *name = make_label(CELL(row, 0)->text, CELL(row, 0)->tone, "heading");
	guint i;

	gtk_label_set_wrap(GTK_LABEL(name), TRUE);
	gtk_label_set_lines(GTK_LABEL(name), 2);
	gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(name), 22);
	gtk_label_set_max_width_chars(GTK_LABEL(name), 22);
	gtk_box_append(GTK_BOX(card), name);
	for (i = 1; i < row->cells->len && i < block->columns->len; i++)
	{
		const BusbarCell *cell = CELL(row, i);
		GtkWidget *line;
		GtkWidget *column;
		GtkWidget *value;

		if (strcmp(cell->text, "-") == 0)
			continue;
		line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
		column = make_label((const gchar *)g_ptr_array_index(block->columns, i), BUSBAR_TONE_DIM, "caption");
		value = draw_cell(cell, FALSE);
		gtk_widget_set_hexpand(value, TRUE);
		gtk_label_set_width_chars(GTK_LABEL(column), 10);
		gtk_box_append(GTK_BOX(line), column);
		gtk_box_append(GTK_BOX(line), value);
		gtk_box_append(GTK_BOX(card), line);
	}
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(item), card);
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(item), row->link != NULL);
	set_link(gui, item, row->link);
	return item;
}

/* Cards are lists of one row each, so that keys and clicks work as in a
 * table. */
static GtkWidget *
draw_cards(
	Gui               *gui,
	const BusbarBlock *block
){
	GtkWidget *flow = gtk_flow_box_new();
	guint i;

	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 6);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 12);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 12);
	for (i = 0; i < block->rows->len; i++)
	{
		GtkWidget *list = gtk_list_box_new();

		gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
		gtk_widget_add_css_class(list, "boxed-list");
		gtk_widget_add_css_class(list, "device-card");
		gtk_widget_set_valign(list, GTK_ALIGN_START);
		g_signal_connect(list, "row-activated", G_CALLBACK(on_row_activated), gui);
		gtk_list_box_append(GTK_LIST_BOX(list), draw_card(gui, block, ROW(block, i)));
		gtk_flow_box_append(GTK_FLOW_BOX(flow), list);
		gtk_widget_set_focusable(gtk_widget_get_parent(list), FALSE);
	}
	return flow;
}

/* A table that is not drawn to its end yet. */
typedef struct
{
	Gui               *gui;
	BusbarDocument    *document;	/* keeps @block */
	const BusbarBlock *block;
	GPtrArray         *groups;
	GtkListBox        *list;
	guint              next;
} More;

static void
more_free(
	gpointer  data,
	GClosure *closure
){
	More *more = (More *)data;

	(void)closure;
	busbar_document_unref(more->document);
	g_ptr_array_unref(more->groups);
	g_free(more);
}

/* Draws the next rows.  Returns whether there are more. */
static gboolean
draw_rows(
	More *more
){
	guint end = MIN(more->next + ROWS_AT_ONCE, more->block->rows->len);

	for (; more->next < end; more->next++)
		gtk_list_box_append(more->list, draw_table_row(more->gui, ROW(more->block, more->next), more->groups));
	return end < more->block->rows->len;
}

static void
on_more(
	GtkButton *button,
	gpointer   user_data
){
	gtk_widget_set_visible(GTK_WIDGET(button), draw_rows((More *)user_data));
}

static void
draw_table(
	Gui               *gui,
	GtkBox            *page,
	BusbarDocument    *document,
	const BusbarBlock *block,
	GPtrArray         *groups,
	gboolean           with_columns
){
	GtkWidget *list = gtk_list_box_new();
	GtkWidget *button = gtk_button_new_with_label("Show more");
	More *more = g_new0(More, 1);

	if (with_columns)
		gtk_box_append(page, draw_columns(gui, block, groups));
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_widget_add_css_class(list, "boxed-list");
	g_signal_connect(list, "row-activated", G_CALLBACK(on_row_activated), gui);
	gtk_box_append(page, list);
	more->gui = gui;
	more->document = busbar_document_ref(document);
	more->block = block;
	more->groups = g_ptr_array_ref(groups);
	more->list = GTK_LIST_BOX(list);
	gtk_widget_set_halign(button, GTK_ALIGN_CENTER);
	gtk_widget_add_css_class(button, "pill");
	gtk_widget_set_visible(button, draw_rows(more));
	g_signal_connect_data(button, "clicked", G_CALLBACK(on_more), more, more_free, G_CONNECT_DEFAULT);
	gtk_box_append(page, button);
}

/**
 * busbar_gtk_draw_document:
 * @gui: the client
 * @document: a page
 * @cards: whether to draw tables as cards
 *
 * Returns: (transfer floating): the page as a widget
 */
GtkWidget *
busbar_gtk_draw_document(
	Gui            *gui,
	BusbarDocument *document,
	gboolean        cards
){
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	g_autoptr(GPtrArray) groups = NULL;
	const BusbarBlock *last_table = NULL;
	guint i;
	guint k;

	gtk_widget_add_css_class(page, "page");
	for (i = 0; i < document->blocks->len; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(document->blocks, i);
		GtkWidget *label;

		switch (block->kind)
		{
		case BUSBAR_BLOCK_HEADING:
			label = make_label(block->text, BUSBAR_TONE_NORMAL, block->level == 1 ? "title-2" : "heading");
			gtk_label_set_wrap(GTK_LABEL(label), TRUE);
			gtk_widget_add_css_class(label, "section");
			gtk_box_append(GTK_BOX(page), label);
			break;
		case BUSBAR_BLOCK_TEXT:
			label = make_label(block->text, block->tone, NULL);
			gtk_label_set_wrap(GTK_LABEL(label), TRUE);
			gtk_box_append(GTK_BOX(page), label);
			break;
		case BUSBAR_BLOCK_TILES:
			gtk_box_append(GTK_BOX(page), draw_tiles(block));
			break;
		case BUSBAR_BLOCK_FACTS:
			gtk_box_append(GTK_BOX(page), draw_facts(block));
			break;
		case BUSBAR_BLOCK_LIST:
			gtk_box_append(GTK_BOX(page), draw_list(gui, block));
			break;
		case BUSBAR_BLOCK_TABLE:
			if (cards && block->rows->len <= ROWS_AT_ONCE)
			{
				gtk_box_append(GTK_BOX(page), draw_cards(gui, block));
				break;
			}
			/* sections of one table line up, and name their columns once */
			if (last_table == NULL || !busbar_block_has_same_columns(last_table, block))
			{
				g_clear_pointer(&groups, g_ptr_array_unref);
				groups = g_ptr_array_new_with_free_func(g_object_unref);
				for (k = 0; k < block->columns->len; k++)
					g_ptr_array_add(groups, gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL));
				draw_table(gui, GTK_BOX(page), document, block, groups, TRUE);
			}
			else
				draw_table(gui, GTK_BOX(page), document, block, groups, FALSE);
			last_table = block;
			break;
		default:
			break;
		}
	}
	return page;
}
