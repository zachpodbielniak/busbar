/* busbar-tui.c - the terminal client: keys, menus, and what they do
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Presentation only: pages come from the library as documents, and every
 * action is a call to BusbarApp.  Keys arrive as events of the main loop,
 * and nothing here waits for anything.
 */

#include "busbar-tui-private.h"

#include <curses.h>
#include <glib-unix.h>
#include <langinfo.h>
#include <locale.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#define MESSAGE_SECONDS 6
#define MAX_TYPED       1024

#define CTRL(c) ((c) & 0x1f)
#define KEY_ESCAPE (27)

static void rebuild(Tui *tui);
static void open_settings(Tui *tui, const gchar *chosen);

/* ── drawing, later ──────────────────────────────────────────────────── */

static gboolean
on_draw(
	gpointer user_data
){
	Tui *tui = (Tui *)user_data;

	tui->draw_id = 0;
	busbar_tui_draw(tui);
	return G_SOURCE_REMOVE;
}

/* Many changes at once are drawn once. */
static void
queue_draw(
	Tui *tui
){
	if (tui->draw_id == 0)
		tui->draw_id = g_idle_add(on_draw, tui);
}

/* ── messages ────────────────────────────────────────────────────────── */

static gboolean
on_message_old(
	gpointer user_data
){
	Tui *tui = (Tui *)user_data;

	tui->message_id = 0;
	g_clear_pointer(&tui->message, g_free);
	queue_draw(tui);
	return G_SOURCE_REMOVE;
}

/* Takes @text. */
static void
say(
	Tui        *tui,
	BusbarTone  tone,
	gchar      *text
){
	g_free(tui->message);
	tui->message = text;
	tui->message_tone = tone;
	g_clear_handle_id(&tui->message_id, g_source_remove);
	tui->message_id = g_timeout_add_seconds(MESSAGE_SECONDS, on_message_old, tui);
	queue_draw(tui);
}

/* A log line on the screen would tear it: it goes where messages do. */
static void
on_log(
	const gchar    *domain,
	GLogLevelFlags  level,
	const gchar    *message,
	gpointer        user_data
){
	(void)domain;
	/* another thread's words cannot be shown from there */
	if ((level & (G_LOG_LEVEL_DEBUG | G_LOG_LEVEL_INFO)) != 0 || !g_main_context_is_owner(NULL))
		return;
	say((Tui *)user_data, BUSBAR_TONE_WARNING, g_strdup(message));
}

/* ── the page ────────────────────────────────────────────────────────── */

static BusbarLine *
line_at(
	GPtrArray *lines,
	guint      i
){
	return (BusbarLine *)g_ptr_array_index(lines, i);
}

/* The handle of the device that an action is about, or NULL. */
static const gchar *
get_subject(
	Tui *tui
){
	guint i;

	if (tui->opened != NULL)
		return tui->opened;
	for (i = 0; tui->lines != NULL && tui->row > 0 && i < tui->lines->len; i++)
		if (line_at(tui->lines, i)->row == tui->row)
			return line_at(tui->lines, i)->link;
	return NULL;
}

/* Scrolls until the chosen row is in sight, with the headings above the
 * first one. */
static void
show_row(
	Tui *tui
){
	guint height = (guint)tui->screen.body_height;
	guint first = G_MAXUINT;
	guint last = 0;
	guint i;

	if (tui->lines == NULL)
		return;
	for (i = 0; i < tui->lines->len; i++)
		if (tui->row > 0 && line_at(tui->lines, i)->row == tui->row)
		{
			first = MIN(first, i);
			last = i;
		}
	if (first != G_MAXUINT)
	{
		if (tui->row == 1 && last < height)
			tui->top = 0;
		if (last >= tui->top + height)
			tui->top = last + 1 - height;
		if (first < tui->top)
			tui->top = first;
	}
	tui->top = MIN(tui->top, tui->lines->len > height ? tui->lines->len - height : 0);
}

/* The chosen device beside the list, where there is room. */
static void
rebuild_detail(
	Tui *tui
){
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	BusbarState *state = busbar_app_get_state(tui->app);
	g_autoptr(BusbarDocument) document = NULL;

	g_clear_pointer(&tui->detail, g_ptr_array_unref);
	options.device = get_subject(tui);
	options.show_ids = tui->show_ids;
	if (tui->screen.detail_width == 0 || state == NULL || options.device == NULL)
		return;
	document = busbar_page_build(BUSBAR_PAGE_DEVICE, state, &options, NULL);
	if (document != NULL)
	{
		const BusbarDevice *device = busbar_snapshot_find_device(state->snapshot, options.device, NULL);
		BusbarBlock *heading = busbar_document_add_heading(document, 1, device->name);

		/* the page itself leaves the name to its title */
		(void)g_ptr_array_steal_index(document->blocks, document->blocks->len - 1);
		g_ptr_array_insert(document->blocks, 0, heading);
		tui->detail = busbar_document_layout(document, (guint)tui->screen.detail_width - 3);
	}
}

/* The page again, from the newest state.  The chosen device stays chosen
 * wherever it is now. */
static void
rebuild(
	Tui *tui
){
	BusbarState *state = busbar_app_get_state(tui->app);
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	g_autofree gchar *chosen = tui->opened == NULL ? g_strdup(get_subject(tui)) : NULL;
	g_autoptr(BusbarDocument) document = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	busbar_tui_measure(tui);
	queue_draw(tui);
	if (state == NULL)
		return;
	options.filter = tui->filter;
	options.device = tui->opened;
	options.show_all = tui->show_all;
	options.show_ids = tui->show_ids;
	options.sort = tui->opened == NULL ? tui->sort : NULL;
	document = busbar_page_build(tui->opened != NULL ? BUSBAR_PAGE_DEVICE : tui->page, state, &options, &error);
	if (document == NULL && tui->opened != NULL)
	{
		/* it was unplugged while it was looked at */
		g_clear_pointer(&tui->opened, g_free);
		tui->row = tui->back_row;
		say(tui, BUSBAR_TONE_WARNING, g_strdup("That device is gone"));
		rebuild(tui);
		return;
	}
	if (document == NULL)
	{
		/* another page's column */
		g_clear_pointer(&tui->sort, g_free);
		options.sort = NULL;
		document = busbar_page_build(tui->page, state, &options, NULL);
	}
	if (tui->opened != NULL)
	{
		const BusbarDevice *device = busbar_snapshot_find_device(state->snapshot, tui->opened, NULL);
		BusbarBlock *heading = busbar_document_add_heading(document, 1, device->name);

		(void)g_ptr_array_steal_index(document->blocks, document->blocks->len - 1);
		g_ptr_array_insert(document->blocks, 0, heading);
	}
	g_ptr_array_set_size(tui->columns, 0);
	for (i = 0; i < document->blocks->len; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(document->blocks, i);
		guint k;

		for (k = 0; block->kind == BUSBAR_BLOCK_TABLE && tui->page != BUSBAR_PAGE_TREE && k < block->columns->len; k++)
			g_ptr_array_add(tui->columns, g_strdup((const gchar *)g_ptr_array_index(block->columns, k)));
		if (tui->columns->len > 0)
			break;
	}
	g_clear_pointer(&tui->lines, g_ptr_array_unref);
	tui->lines = busbar_document_layout(document, (guint)MAX(tui->screen.body_width - 2, 1));
	tui->n_rows = 0;
	for (i = 0; i < tui->lines->len; i++)
	{
		const BusbarLine *line = line_at(tui->lines, i);

		if (chosen != NULL && line->row > tui->n_rows && g_strcmp0(line->link, chosen) == 0)
		{
			tui->row = line->row;
			g_clear_pointer(&chosen, g_free);
		}
		tui->n_rows = MAX(tui->n_rows, line->row);
	}
	tui->row = tui->opened != NULL || tui->n_rows == 0 ? 0 : CLAMP(tui->row, 1, tui->n_rows);
	show_row(tui);
	rebuild_detail(tui);
}

static void
go_to_page(
	Tui        *tui,
	BusbarPage  page
){
	g_clear_pointer(&tui->opened, g_free);
	tui->page = page;
	tui->row = 1;
	tui->top = 0;
	/* so that the chosen device of the last page is not looked for */
	g_clear_pointer(&tui->lines, g_ptr_array_unref);
	rebuild(tui);
}

/*
 * busbar_tui_next_page:
 * @page: (inout): a page, or -1 to begin
 * @step: 1 or -1
 *
 * Steps through the pages in the list at the side.  The device page is
 * not on it: one gets there by opening a device.
 *
 * Returns: whether there was another
 */
gboolean
busbar_tui_next_page(
	gint *page,
	gint  step
){
	gint next = *page + step;

	if (next == BUSBAR_PAGE_DEVICE)
		next += step;
	if (next < 0 || next >= BUSBAR_N_PAGES)
		return FALSE;
	*page = next;
	return TRUE;
}

static void
step_page(
	Tui  *tui,
	gint  step
){
	gint page = (gint)tui->page;

	if (!busbar_tui_next_page(&page, step))
	{
		page = step > 0 ? -1 : BUSBAR_N_PAGES;
		(void)busbar_tui_next_page(&page, step);
	}
	go_to_page(tui, (BusbarPage)page);
}

/* Moves by rows, or by lines where there are none to choose. */
static void
move_by(
	Tui  *tui,
	gint  step
){
	if (tui->lines == NULL)
		return;
	if (tui->row > 0)
		tui->row = (guint)CLAMP((gint)tui->row + step, 1, (gint)tui->n_rows);
	else
		tui->top = (guint)MAX((gint)tui->top + step, 0);
	show_row(tui);
	rebuild_detail(tui);
	queue_draw(tui);
}

static void
open_row(
	Tui *tui
){
	const gchar *link = get_subject(tui);

	if (tui->opened != NULL || link == NULL)
		return;
	tui->opened = g_strdup(link);
	tui->back_row = tui->row;
	tui->top = 0;
	rebuild(tui);
}

/* Back from a device, then from a filter. */
static void
go_back(
	Tui *tui
){
	if (tui->opened != NULL)
	{
		g_clear_pointer(&tui->opened, g_free);
		tui->row = tui->back_row;
		g_clear_pointer(&tui->lines, g_ptr_array_unref);
	}
	else
		g_clear_pointer(&tui->filter, g_free);
	rebuild(tui);
}

/* ── the input line ──────────────────────────────────────────────────── */

/* Takes @prompt. */
static void
ask(
	Tui         *tui,
	gchar       *prompt,
	const gchar *text,
	TextFunc     on_input,
	TextFunc     on_typing
){
	g_free(tui->prompt);
	g_free(tui->before);
	tui->prompt = prompt;
	tui->before = g_strdup(text);
	g_string_assign(tui->input, text != NULL ? text : "");
	tui->on_input = on_input;
	tui->on_typing = on_typing;
	tui->mode = MODE_INPUT;
	queue_draw(tui);
}

static void
input_key(
	Tui     *tui,
	gint     code,
	wint_t   c
){
	gboolean special = code == KEY_CODE_YES;

	if (!special && c == KEY_ESCAPE)
	{
		tui->mode = MODE_PAGE;
		if (tui->on_typing != NULL)
			tui->on_typing(tui, tui->before != NULL ? tui->before : "");
	}
	else if ((!special && (c == '\n' || c == '\r')) || (special && c == KEY_ENTER))
	{
		g_autofree gchar *text = g_strdup(tui->input->str);

		tui->mode = MODE_PAGE;
		tui->on_input(tui, text);
	}
	else
	{
		if ((special && c == KEY_BACKSPACE) || (!special && (c == 127 || c == CTRL('H'))))
		{
			if (tui->input->len > 0)
				g_string_truncate(tui->input, (gsize)(g_utf8_prev_char(tui->input->str + tui->input->len) - tui->input->str));
		}
		else if (!special && c == CTRL('U'))
			g_string_truncate(tui->input, 0);
		else if (!special && c == CTRL('W'))
		{
			while (tui->input->len > 0 && tui->input->str[tui->input->len - 1] == ' ')
				g_string_truncate(tui->input, tui->input->len - 1);
			while (tui->input->len > 0 && tui->input->str[tui->input->len - 1] != ' ')
				g_string_truncate(tui->input, tui->input->len - 1);
		}
		else if (!special && g_unichar_isprint((gunichar)c) && tui->input->len < MAX_TYPED)
			g_string_append_unichar(tui->input, (gunichar)c);
		if (tui->on_typing != NULL)
			tui->on_typing(tui, tui->input->str);
	}
	queue_draw(tui);
}

/* ── menus ───────────────────────────────────────────────────────────── */

static void
menu_item_free(
	gpointer data
){
	MenuItem *item = (MenuItem *)data;

	g_free(item->value);
	g_free(item->label);
	g_free(item->note);
	g_free(item);
}

/* Takes @title.  Items follow. */
static void
open_menu(
	Tui      *tui,
	gchar    *title,
	TextFunc  on_pick,
	TextFunc  on_move
){
	g_free(tui->menu_title);
	tui->menu_title = title;
	g_ptr_array_set_size(tui->menu, 0);
	tui->menu_index = 0;
	tui->menu_top = 0;
	tui->on_pick = on_pick;
	tui->on_move = on_move;
	tui->mode = MODE_MENU;
	queue_draw(tui);
}

static void
add_item(
	Tui         *tui,
	const gchar *value,
	const gchar *label,
	const gchar *note,
	gboolean     is_chosen
){
	MenuItem *item = g_new0(MenuItem, 1);

	item->value = g_strdup(value);
	item->label = g_strdup(label);
	item->note = g_strdup(note);
	if (is_chosen)
		tui->menu_index = tui->menu->len;
	g_ptr_array_add(tui->menu, item);
}

static void
pick(
	Tui *tui
){
	g_autofree gchar *value = NULL;

	if (tui->menu_index >= tui->menu->len)
		return;
	/* the callback may open another menu */
	value = g_strdup(((const MenuItem *)g_ptr_array_index(tui->menu, tui->menu_index))->value);
	tui->mode = MODE_PAGE;
	tui->on_pick(tui, value);
	queue_draw(tui);
}

static void
menu_move(
	Tui  *tui,
	gint  step
){
	if (tui->menu->len == 0)
		return;
	tui->menu_index = (guint)CLAMP((gint)tui->menu_index + step, 0, (gint)tui->menu->len - 1);
	if (tui->on_move != NULL)
		tui->on_move(tui, ((const MenuItem *)g_ptr_array_index(tui->menu, tui->menu_index))->value);
	queue_draw(tui);
}

static void
menu_key(
	Tui    *tui,
	gint    code,
	wint_t  c
){
	gboolean special = code == KEY_CODE_YES;

	if ((special && c == KEY_DOWN) || (!special && (c == 'j' || c == CTRL('N'))))
		menu_move(tui, 1);
	else if ((special && c == KEY_UP) || (!special && (c == 'k' || c == CTRL('P'))))
		menu_move(tui, -1);
	else if ((special && c == KEY_NPAGE) || (!special && c == CTRL('D')))
		menu_move(tui, 10);
	else if ((special && c == KEY_PPAGE) || (!special && c == CTRL('U')))
		menu_move(tui, -10);
	else if ((special && c == KEY_ENTER) || (!special && (c == '\n' || c == '\r' || c == ' ')))
		pick(tui);
	else if (!special && (c == KEY_ESCAPE || c == 'q'))
	{
		tui->mode = MODE_PAGE;
		/* NULL: nothing was picked */
		if (tui->on_move != NULL)
			tui->on_move(tui, NULL);
		queue_draw(tui);
	}
}

/* ── actions ─────────────────────────────────────────────────────────── */

/* The end of an action: what it did, or why it could not. */
static void
report(
	Tui          *tui,
	gboolean      worked,
	const gchar  *done,
	const GError *error
){
	say(tui, worked ? BUSBAR_TONE_GOOD : BUSBAR_TONE_BAD, g_strdup(worked ? done : error->message));
}

/* The chosen device; says so when there is none. */
static const BusbarDevice *
need_device(
	Tui *tui
){
	const gchar *handle = get_subject(tui);
	BusbarState *state = busbar_app_get_state(tui->app);

	if (handle == NULL || state == NULL)
	{
		say(tui, BUSBAR_TONE_WARNING, g_strdup("Choose a device first"));
		return NULL;
	}
	/* what is asked about it later is about this one, wherever one moved */
	g_free(tui->subject);
	tui->subject = g_strdup(handle);
	return busbar_snapshot_find_device(state->snapshot, handle, NULL);
}

static void
on_scanned(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_refresh_finish(BUSBAR_APP(source), result, &error);

	report((Tui *)user_data, worked, "Scanned", error);
}

static void
do_scan(
	Tui *tui
){
	busbar_app_refresh_async(tui->app, NULL, on_scanned, tui);
}

static void
on_ejected(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_eject_finish(BUSBAR_APP(source), result, &error);

	report((Tui *)user_data, worked, "It can be unplugged", error);
}

static void
on_eject_answer(
	Tui         *tui,
	const gchar *value
){
	if (*value == '\0')
		return;
	say(tui, BUSBAR_TONE_NORMAL, g_strdup("Unmounting…"));
	busbar_app_eject_async(tui->app, tui->subject, NULL, on_ejected, tui);
}

static void
do_eject(
	Tui *tui
){
	const BusbarDevice *device = need_device(tui);

	if (device == NULL)
		return;
	if (!device->is_removable || device->block == NULL)
	{
		say(tui, BUSBAR_TONE_WARNING, g_strdup_printf("%s is not a drive that can be ejected", device->name));
		return;
	}
	open_menu(tui, g_strdup_printf("Unmount and turn off %s?", device->name), on_eject_answer, NULL);
	add_item(tui, "", "No", NULL, TRUE);
	add_item(tui, "yes", "Yes, eject it", device->block, FALSE);
}

static void
on_renamed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_rename_finish(BUSBAR_APP(source), result, &error);

	report((Tui *)user_data, worked, "Renamed", error);
}

static void
on_name(
	Tui         *tui,
	const gchar *text
){
	busbar_app_rename_async(tui->app, tui->subject, text, NULL, on_renamed, tui);
}

static void
do_rename(
	Tui *tui
){
	const BusbarDevice *device = need_device(tui);

	if (device != NULL)
		ask(tui, g_strdup("Name (empty for its own): "), device->name, on_name, NULL);
}

static void
on_placed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_place_finish(BUSBAR_APP(source), result, &error);

	report((Tui *)user_data, worked, "Noted", error);
}

static void
on_place(
	Tui         *tui,
	const gchar *value
){
	BusbarPlacement place;

	if (busbar_placement_from_name(value, &place))
		busbar_app_place_async(tui->app, tui->subject, place, NULL, on_placed, tui);
}

static void
do_place(
	Tui *tui
){
	const BusbarDevice *device = need_device(tui);
	guint i;

	if (device == NULL)
		return;
	open_menu(tui, g_strdup_printf("Where is the port of %s?", device->name), on_place, NULL);
	for (i = BUSBAR_PLACEMENT_BACK; i <= BUSBAR_PLACEMENT_INTERNAL; i++)
	{
		const gchar *label = busbar_placement_get_label((BusbarPlacement)i);

		add_item(tui, label, label, NULL, device->placement == (BusbarPlacement)i);
	}
	add_item(tui, "auto", "Let busbar find out", NULL, device->placement == BUSBAR_PLACEMENT_UNKNOWN);
}

static void
on_opened(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Tui *tui = (Tui *)user_data;
	g_autoptr(GError) error = NULL;

	(void)source;
	/* the address stays on the screen, for a terminal without a browser */
	if (!g_app_info_launch_default_for_uri_finish(result, &error) && tui->message == NULL)
		report(tui, FALSE, NULL, error);
}

static void
do_search(
	Tui *tui
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *uri = NULL;

	if (need_device(tui) == NULL)
		return;
	uri = busbar_app_get_search_uri(tui->app, tui->subject, &error);
	if (uri == NULL)
	{
		report(tui, FALSE, NULL, error);
		return;
	}
	say(tui, BUSBAR_TONE_ACCENT, g_strdup(uri));
	g_app_info_launch_default_for_uri_async(uri, NULL, NULL, on_opened, tui);
}

/* ── exporting ───────────────────────────────────────────────────────── */

static void
on_written(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Tui *tui = (Tui *)user_data;
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_output_write_finish(result, &error);
	g_autofree gchar *done = g_strconcat("Written to ", tui->subject_path, NULL);

	(void)source;
	report(tui, worked, done, error);
}

static void
write_report(
	Tui *tui
){
	BusbarState *state = busbar_app_get_state(tui->app);
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	BusbarRenderOptions render = { BUSBAR_FORMAT_TEXT, 0, FALSE, NULL };
	const gchar *dot = strrchr(tui->subject_path, '.');
	g_autoptr(GError) error = NULL;
	g_autofree gchar *text = NULL;

	if (dot == NULL || !busbar_format_from_name(dot + 1, &render.format))
	{
		say(tui, BUSBAR_TONE_BAD, g_strdup("The name has to end in .html, .md, .org, .txt, .json, .yaml or .csv"));
		return;
	}
	options.filter = tui->filter;
	options.device = tui->opened;
	options.show_all = tui->show_all;
	options.show_ids = tui->show_ids;
	options.sort = tui->whole ? NULL : tui->sort;
	render.theme = busbar_app_get_theme(tui->app);
	text = tui->whole ? busbar_report_render(state, &options, &render)
	                  : busbar_page_render(tui->opened != NULL ? BUSBAR_PAGE_DEVICE : tui->page, state, &options, &render, &error);
	if (text == NULL)
		report(tui, FALSE, NULL, error);
	else
		busbar_output_write_async(tui->subject_path, text, NULL, on_written, tui);
}

static void
on_overwrite(
	Tui         *tui,
	const gchar *value
){
	if (*value != '\0')
		write_report(tui);
}

static void
on_looked(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Tui *tui = (Tui *)user_data;
	g_autoptr(GFileInfo) info = g_file_query_info_finish(G_FILE(source), result, NULL);

	if (info == NULL)
	{
		write_report(tui);
		return;
	}
	open_menu(tui, g_strdup_printf("%s exists. Replace it?", tui->subject_path), on_overwrite, NULL);
	add_item(tui, "", "No", NULL, TRUE);
	add_item(tui, "yes", "Yes, replace it", NULL, FALSE);
}

static void
on_path(
	Tui         *tui,
	const gchar *text
){
	g_autoptr(GFile) file = NULL;

	if (*text == '\0' || busbar_app_get_state(tui->app) == NULL)
		return;
	g_free(tui->subject_path);
	tui->subject_path = g_str_has_prefix(text, "~/") ? g_build_filename(g_get_home_dir(), text + 2, NULL) : g_strdup(text);
	file = g_file_new_for_path(tui->subject_path);
	g_file_query_info_async(file, G_FILE_ATTRIBUTE_STANDARD_TYPE, G_FILE_QUERY_INFO_NONE, G_PRIORITY_DEFAULT, NULL, on_looked, tui);
}

static void
on_export_what(
	Tui         *tui,
	const gchar *value
){
	g_autofree gchar *path = g_strdup_printf("~/busbar-%s.html", value);

	tui->whole = strcmp(value, "report") == 0;
	ask(tui, g_strdup("File (.html .md .org .txt .json .yaml .csv): "), path, on_path, NULL);
}

static void
do_export(
	Tui *tui
){
	open_menu(tui, g_strdup("Export"), on_export_what, NULL);
	add_item(tui, "report", "Every page", "one file with everything", TRUE);
	add_item(tui, busbar_page_get_name(tui->opened != NULL ? BUSBAR_PAGE_DEVICE : tui->page), "This page", "as it is filtered and sorted", FALSE);
}

/* ── themes and settings ─────────────────────────────────────────────── */

static void
on_configured(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;

	if (!busbar_app_configure_finish(BUSBAR_APP(source), result, &error))
		report((Tui *)user_data, FALSE, NULL, error);
}

static void
on_theme(
	Tui         *tui,
	const gchar *value
){
	busbar_app_configure_async(tui->app, "general.theme", value, NULL, on_configured, tui);
}

/* Shows a theme while one looks for one; NULL goes back to the first. */
static void
on_theme_move(
	Tui         *tui,
	const gchar *value
){
	(void)busbar_app_set_theme(tui->app, value != NULL ? value : tui->before, NULL);
}

static void
do_theme(
	Tui *tui
){
	GListModel *themes = busbar_app_get_themes(tui->app);
	const gchar *current = busbar_theme_get_name(busbar_app_get_theme(tui->app));
	guint i;

	g_free(tui->before);
	tui->before = g_strdup(current);
	open_menu(tui, g_strdup("Theme"), on_theme, on_theme_move);
	for (i = 0; i < g_list_model_get_n_items(themes); i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(themes, i);
		BusbarThemeVariant variant = busbar_theme_get_variant(theme);

		add_item(tui, busbar_theme_get_name(theme), busbar_theme_get_label(theme),
		         variant == BUSBAR_THEME_LIGHT ? "light" : variant == BUSBAR_THEME_DARK ? "dark" : "the terminal's own",
		         strcmp(busbar_theme_get_name(theme), current) == 0);
	}
}

/* Saves @tui->subject's new value and shows the settings again. */
static void
save_setting(
	Tui         *tui,
	const gchar *value
){
	g_autofree gchar *name = g_strdup(tui->subject);

	busbar_app_configure_async(tui->app, name, value, NULL, on_configured, tui);
	open_settings(tui, name);
}

static void
on_setting(
	Tui         *tui,
	const gchar *name
){
	BusbarConfig *config = busbar_app_get_config(tui->app);
	const BusbarConfigKey *keys;
	const BusbarConfigKey *key = NULL;
	const gchar *value = busbar_config_get_text(config, name);
	guint n;
	guint i;

	keys = busbar_config_get_keys(&n);
	for (i = 0; i < n; i++)
		if (strcmp(keys[i].name, name) == 0)
			key = &keys[i];
	g_free(tui->subject);
	tui->subject = g_strdup(name);
	if (strcmp(name, "general.theme") == 0)
		do_theme(tui);
	else if (key->kind == BUSBAR_CONFIG_BOOL)
		save_setting(tui, busbar_config_get_bool(config, name) ? "false" : "true");
	else if (key->choices != NULL)
	{
		g_auto(GStrv) choices = g_strsplit(key->choices, "|", -1);

		open_menu(tui, g_strdup(key->description), save_setting, NULL);
		for (i = 0; choices[i] != NULL; i++)
			add_item(tui, choices[i], choices[i], NULL, strcmp(choices[i], value) == 0);
	}
	else
		ask(tui, g_strdup_printf("%s: ", name), value, save_setting, NULL);
}

static void
open_settings(
	Tui         *tui,
	const gchar *chosen
){
	BusbarConfig *config = busbar_app_get_config(tui->app);
	const BusbarConfigKey *keys;
	guint n;
	guint i;

	keys = busbar_config_get_keys(&n);
	open_menu(tui, g_strdup("Settings"), on_setting, NULL);
	for (i = 0; i < n; i++)
	{
		const gchar *value = busbar_config_get_text(config, keys[i].name);
		g_autofree gchar *label = g_strdup_printf("%-24s  %s", keys[i].name, *value != '\0' ? value : "-");

		add_item(tui, keys[i].name, label, keys[i].description, g_strcmp0(keys[i].name, chosen) == 0);
	}
}

static void
do_configure(
	Tui *tui
){
	open_settings(tui, NULL);
}

/* ── keys ────────────────────────────────────────────────────────────── */

static void
on_filter(
	Tui         *tui,
	const gchar *text
){
	g_free(tui->filter);
	tui->filter = *text != '\0' ? g_strdup(text) : NULL;
	rebuild(tui);
}

static void
do_filter(
	Tui *tui
){
	if (tui->opened != NULL)
		go_back(tui);
	ask(tui, g_strdup("/"), tui->filter, on_filter, on_filter);
}

/* The next column, and after the last the page's own order. */
static void
do_sort(
	Tui *tui
){
	const gchar *now = tui->sort != NULL ? tui->sort + (*tui->sort == '-') : NULL;
	guint next = 0;
	guint i;

	for (i = 0; now != NULL && i < tui->columns->len; i++)
		if (strcmp((const gchar *)g_ptr_array_index(tui->columns, i), now) == 0)
			next = i + 1;
	g_free(tui->sort);
	tui->sort = next < tui->columns->len ? g_strdup((const gchar *)g_ptr_array_index(tui->columns, next)) : NULL;
	rebuild(tui);
}

static void
do_reverse(
	Tui *tui
){
	gchar *sort;

	if (tui->sort == NULL)
		return;
	sort = *tui->sort == '-' ? g_strdup(tui->sort + 1) : g_strconcat("-", tui->sort, NULL);
	g_free(tui->sort);
	tui->sort = sort;
	rebuild(tui);
}

static void
do_show_all(
	Tui *tui
){
	tui->show_all = !tui->show_all;
	say(tui, BUSBAR_TONE_NORMAL, g_strdup(tui->show_all ? "Hubs and controllers are listed" : "Hubs and controllers are left out"));
	rebuild(tui);
}

static void
do_show_ids(
	Tui *tui
){
	tui->show_ids = !tui->show_ids;
	say(tui, BUSBAR_TONE_NORMAL, g_strdup(tui->show_ids ? "Serial numbers and addresses are shown" : "Serial numbers and addresses are left out"));
	rebuild(tui);
}

static void
do_help(
	Tui *tui
){
	tui->mode = MODE_HELP;
	queue_draw(tui);
}

static void
do_quit(
	Tui *tui
){
	if (tui->opened != NULL)
		go_back(tui);
	else
		g_main_loop_quit(tui->loop);
}

/* Without a function: listed for the help, done in page_key(). */
static const Key keys[] =
{
	{ 0, "j k ↑ ↓", "Move; g and G for the first and last", NULL },
	{ 0, "Enter", "Open the device", NULL },
	{ 0, "Esc", "Back; then clear the filter", NULL },
	{ 0, "Tab h l 1-0", "Another page", NULL },
	{ '/', "/", "Filter as you type, as bus:usb is:slow", do_filter },
	{ 's', "s", "Sort by the next column", do_sort },
	{ 'S', "S", "Turn the order around", do_reverse },
	{ 'a', "a", "List hubs and controllers too", do_show_all },
	{ 'i', "i", "Show serial numbers and addresses", do_show_ids },
	{ '?', "?", "These keys", do_help },
	{ 'q', "q", "Quit", do_quit }
};

/* The array's size makes room for every action, and test-tui fails when
 * one has no key. */
static const Key action_keys[BUSBAR_N_ACTIONS] =
{
	{ 'r', "r", NULL, do_scan },
	{ 'e', "e", NULL, do_eject },
	{ 'n', "n", NULL, do_rename },
	{ 'p', "p", NULL, do_place },
	{ 'o', "o", NULL, do_search },
	{ 'x', "x", NULL, do_export },
	{ 't', "t", NULL, do_theme },
	{ 'c', "c", NULL, do_configure }
};

/*
 * busbar_tui_get_keys:
 * @n_keys: (out): how many there are
 *
 * Returns: the keys that are not an action's
 */
const Key *
busbar_tui_get_keys(
	guint *n_keys
){
	*n_keys = G_N_ELEMENTS(keys);
	return keys;
}

/*
 * busbar_tui_get_action_key:
 * @action: an action
 *
 * Returns: its key
 */
const Key *
busbar_tui_get_action_key(
	BusbarAction action
){
	return &action_keys[action];
}

static void
page_key(
	Tui    *tui,
	gint    code,
	wint_t  c
){
	gboolean special = code == KEY_CODE_YES;
	gint page = tui->screen.body_height;
	guint i;

	if ((special && c == KEY_DOWN) || (!special && c == 'j'))
		move_by(tui, 1);
	else if ((special && c == KEY_UP) || (!special && c == 'k'))
		move_by(tui, -1);
	else if ((special && c == KEY_NPAGE) || (!special && (c == ' ' || c == CTRL('F'))))
		move_by(tui, page);
	else if ((special && c == KEY_PPAGE) || (!special && c == CTRL('B')))
		move_by(tui, -page);
	else if (!special && c == CTRL('D'))
		move_by(tui, page / 2);
	else if (!special && c == CTRL('U'))
		move_by(tui, -page / 2);
	else if ((special && c == KEY_HOME) || (!special && c == 'g'))
		move_by(tui, -100000);
	else if ((special && c == KEY_END) || (!special && c == 'G'))
		move_by(tui, 100000);
	else if ((special && c == KEY_RIGHT) || (!special && (c == 'l' || c == '\t')))
		step_page(tui, 1);
	else if ((special && (c == KEY_LEFT || c == KEY_BTAB)) || (!special && c == 'h'))
		step_page(tui, -1);
	else if ((special && c == KEY_ENTER) || (!special && (c == '\n' || c == '\r')))
		open_row(tui);
	else if ((special && c == KEY_BACKSPACE) || (!special && (c == KEY_ESCAPE || c == 127)))
		go_back(tui);
	else if (!special && c >= '0' && c <= '9')
	{
		gint number = c == '0' ? 10 : (gint)(c - '0');
		gint to = -1;

		while (number > 0 && busbar_tui_next_page(&to, 1))
			number--;
		if (number == 0)
			go_to_page(tui, (BusbarPage)to);
	}
	else if (!special && c == CTRL('L'))
	{
		clearok(stdscr, TRUE);
		queue_draw(tui);
	}
	for (i = 0; !special && i < G_N_ELEMENTS(keys); i++)
		if (keys[i].run != NULL && c == (wint_t)keys[i].key)
		{
			keys[i].run(tui);
			return;
		}
	for (i = 0; !special && i < BUSBAR_N_ACTIONS; i++)
		if (c == (wint_t)action_keys[i].key)
			action_keys[i].run(tui);
}

static void
mouse(
	Tui *tui
){
	const Screen *s = &tui->screen;
	MEVENT event;
	gint line;

	if (getmouse(&event) != OK)
		return;
	if ((event.bstate & (BUTTON4_PRESSED | BUTTON5_PRESSED)) != 0)
	{
		gint step = (event.bstate & BUTTON4_PRESSED) != 0 ? -1 : 1;

		if (tui->mode == MODE_MENU)
			menu_move(tui, step);
		else if (tui->mode == MODE_PAGE)
			move_by(tui, 3 * step);
		return;
	}
	if (tui->mode != MODE_PAGE || (event.bstate & BUTTON1_PRESSED) == 0 || event.y < 1 || event.y > s->body_height)
		return;
	if (event.x < s->side_width)
	{
		gint number = event.y;
		gint to = -1;

		while (number > 0 && busbar_tui_next_page(&to, 1))
			number--;
		if (number == 0)
			go_to_page(tui, (BusbarPage)to);
		return;
	}
	line = (gint)tui->top + event.y - 1;
	if (event.x < s->body_x + s->body_width && tui->lines != NULL && line < (gint)tui->lines->len)
	{
		guint row = line_at(tui->lines, (guint)line)->row;

		/* the chosen one again opens it */
		if (row != 0 && row == tui->row)
			open_row(tui);
		else if (row != 0)
		{
			tui->row = row;
			move_by(tui, 0);
		}
	}
}

/* ── events of the main loop ─────────────────────────────────────────── */

static gboolean
on_keys(
	gint         fd,
	GIOCondition condition,
	gpointer     user_data
){
	Tui *tui = (Tui *)user_data;
	wint_t c = 0;
	gint code;

	(void)fd;
	/* wget_wch() does not wait: nodelay() is on */
	while ((code = wget_wch(stdscr, &c)) != ERR)
	{
		if (code == KEY_CODE_YES && c == KEY_RESIZE)
			rebuild(tui);
		else if (code == KEY_CODE_YES && c == KEY_MOUSE)
			mouse(tui);
		else if (tui->mode == MODE_INPUT)
			input_key(tui, code, c);
		else if (tui->mode == MODE_MENU)
			menu_key(tui, code, c);
		else if (tui->mode == MODE_HELP)
		{
			tui->mode = MODE_PAGE;
			queue_draw(tui);
		}
		else
			page_key(tui, code, c);
	}
	/* the terminal is gone */
	if ((condition & (G_IO_HUP | G_IO_ERR)) != 0)
	{
		g_main_loop_quit(tui->loop);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

static gboolean
on_resized(
	gpointer user_data
){
	endwin();
	refresh();
	rebuild((Tui *)user_data);
	return G_SOURCE_CONTINUE;
}

static gboolean
on_ended(
	gpointer user_data
){
	g_main_loop_quit(((Tui *)user_data)->loop);
	return G_SOURCE_CONTINUE;
}

static void
on_changed(
	BusbarApp *app,
	gpointer   user_data
){
	(void)app;
	rebuild((Tui *)user_data);
}

static void
on_theme_changed(
	BusbarApp  *app,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)pspec;
	busbar_tui_apply_theme(busbar_app_get_theme(app));
	queue_draw((Tui *)user_data);
}

static void
on_busy(
	BusbarApp  *app,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)app;
	(void)pspec;
	queue_draw((Tui *)user_data);
}

static void
on_event(
	BusbarApp         *app,
	const BusbarEvent *event,
	gpointer           user_data
){
	(void)app;
	say((Tui *)user_data, event->kind == BUSBAR_EVENT_DROPOUT ? BUSBAR_TONE_BAD : BUSBAR_TONE_ACCENT,
	    g_strdup_printf("%s: %s", busbar_event_kind_get_label(event->kind), event->name));
}

/* ── running ─────────────────────────────────────────────────────────── */

static void
start_screen(
	Tui *tui
){
	/* lines and arrows need UTF-8 */
	if (strcmp(nl_langinfo(CODESET), "UTF-8") != 0)
		(void)setlocale(LC_CTYPE, "C.UTF-8");
	initscr();
	cbreak();
	noecho();
	nonl();
	set_escdelay(25);
	keypad(stdscr, TRUE);
	nodelay(stdscr, TRUE);
	mousemask(BUTTON1_PRESSED | BUTTON4_PRESSED | BUTTON5_PRESSED, NULL);
	mouseinterval(0);
	if (has_colors())
	{
		start_color();
		use_default_colors();
	}
	busbar_tui_apply_theme(busbar_app_get_theme(tui->app));
}

/**
 * busbar_tui_run:
 * @app: a loaded app
 * @options: the parsed command line; its words are a page and a filter
 *
 * Returns: the program's exit status
 */
int
busbar_tui_run(
	BusbarApp           *app,
	const ClientOptions *options
){
	Tui tui;
	GLogFunc log_before;
	guint sources[5];
	guint i;

	memset(&tui, 0, sizeof tui);
	tui.app = app;
	tui.options = options;
	if (!client_parse_page(options, &tui.page, &tui.opened, &tui.filter))
		return EXIT_USAGE;
	tui.show_all = options->show_all || busbar_config_get_bool(busbar_app_get_config(app), "general.show_all");
	tui.show_ids = options->show_ids;
	tui.sort = g_strdup(options->sort);
	tui.row = 1;
	tui.input = g_string_new(NULL);
	tui.menu = g_ptr_array_new_with_free_func(menu_item_free);
	tui.columns = g_ptr_array_new_with_free_func(g_free);
	tui.loop = g_main_loop_new(NULL, FALSE);

	start_screen(&tui);
	log_before = g_log_set_default_handler(on_log, &tui);
	g_signal_connect(app, "changed", G_CALLBACK(on_changed), &tui);
	g_signal_connect(app, "event", G_CALLBACK(on_event), &tui);
	g_signal_connect(app, "notify::theme", G_CALLBACK(on_theme_changed), &tui);
	g_signal_connect(app, "notify::busy", G_CALLBACK(on_busy), &tui);
	sources[0] = g_unix_fd_add(STDIN_FILENO, G_IO_IN | G_IO_HUP | G_IO_ERR, on_keys, &tui);
	sources[1] = g_unix_signal_add(SIGWINCH, on_resized, &tui);
	sources[2] = g_unix_signal_add(SIGTERM, on_ended, &tui);
	sources[3] = g_unix_signal_add(SIGINT, on_ended, &tui);
	sources[4] = g_unix_signal_add(SIGHUP, on_ended, &tui);
	rebuild(&tui);
	busbar_app_start_watching(app);
	g_main_loop_run(tui.loop);

	/* the terminal first: whatever comes now is seen */
	endwin();
	g_log_set_default_handler(log_before, NULL);
	busbar_app_stop_watching(app);
	g_signal_handlers_disconnect_by_data(app, &tui);
	for (i = 0; i < G_N_ELEMENTS(sources); i++)
		if (g_main_context_find_source_by_id(NULL, sources[i]) != NULL)
			g_source_remove(sources[i]);
	g_clear_handle_id(&tui.draw_id, g_source_remove);
	g_clear_handle_id(&tui.message_id, g_source_remove);
	g_main_loop_unref(tui.loop);
	g_clear_pointer(&tui.lines, g_ptr_array_unref);
	g_clear_pointer(&tui.detail, g_ptr_array_unref);
	g_ptr_array_unref(tui.columns);
	g_ptr_array_unref(tui.menu);
	g_string_free(tui.input, TRUE);
	g_free(tui.opened);
	g_free(tui.filter);
	g_free(tui.sort);
	g_free(tui.message);
	g_free(tui.prompt);
	g_free(tui.before);
	g_free(tui.menu_title);
	g_free(tui.subject);
	g_free(tui.subject_path);
	return EXIT_DONE;
}
