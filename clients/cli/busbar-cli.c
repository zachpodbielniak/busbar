/* busbar-cli.c - the command line client: one question, one answer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Presentation only.  A query is a page of the library's, drawn by one of
 * its renderers; every other command is a call to BusbarApp.  The work is
 * a chain of asynchronous steps under one main loop.
 */

#include "busbar-client.h"

#include <gio/gunixinputstream.h>
#include <gio/gunixoutputstream.h>
#include <glib-unix.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef struct _Cli Cli;

typedef void (*CommandFunc)(Cli *cli);

typedef struct
{
	const gchar *name;
	guint        least;	/* how many words must follow */
	gboolean     scans;	/* wants a state before it runs */
	CommandFunc  run;
	const gchar *usage;
} Command;

struct _Cli
{
	BusbarApp           *app;
	const ClientOptions *options;
	GMainLoop           *loop;
	const Command       *command;	/* NULL for a page */
	BusbarPage           page;
	gchar              **words;	/* what follows the command */
	gchar               *rest;	/* the same as one text */
	BusbarFormat         format;
	gchar               *said;	/* to print once a step is done */
	gchar               *last;	/* watch: the last event printed */
	gboolean             started;
	int                  status;
};

/* ── small pieces ────────────────────────────────────────────────────── */

static void
fail(
	Cli          *cli,
	int           status,
	const GError *error
){
	g_printerr("busbar: %s\n", error->message);
	cli->status = status;
	g_main_loop_quit(cli->loop);
}

static gboolean
use_color(void)
{
	const gchar *no_color = g_getenv("NO_COLOR");

	return isatty(STDOUT_FILENO) && (no_color == NULL || *no_color == '\0') && g_strcmp0(g_getenv("TERM"), "dumb") != 0;
}

/* The terminal's width; no limit when the output goes elsewhere. */
static guint
columns(void)
{
	struct winsize size;

	if (!isatty(STDOUT_FILENO))
		return 0;
	return ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col > 0 ? size.ws_col : 80;
}

static void
fill_render(
	Cli                 *cli,
	BusbarRenderOptions *render
){
	gboolean to_terminal = cli->options->output == NULL;

	render->format = cli->format;
	render->width = to_terminal ? columns() : 0;
	render->color = to_terminal && use_color();
	render->theme = busbar_app_get_theme(cli->app);
}

static void
on_written(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;

	(void)source;
	/* `busbar list | head` has seen enough: no error */
	if (busbar_output_write_finish(result, &error) || g_error_matches(error, G_IO_ERROR, G_IO_ERROR_BROKEN_PIPE))
		g_main_loop_quit(cli->loop);
	else
		fail(cli, EXIT_ISSUES, error);
}

/* Prints @text and ends the program. */
static void
write_and_quit(
	Cli         *cli,
	const gchar *text
){
	busbar_output_write_async(cli->options->output, text, NULL, on_written, cli);
}

/* The end of a command that changes something: @cli->said, or why not. */
static void
finish_change(
	Cli          *cli,
	gboolean      worked,
	const GError *error
){
	if (!worked)
		fail(cli, EXIT_ISSUES, error);
	else if (cli->options->quiet)
		g_main_loop_quit(cli->loop);
	else
		write_and_quit(cli, cli->said);
}

/* ── pages ───────────────────────────────────────────────────────────── */

static void
show_page(
	Cli *cli
){
	BusbarState *state = busbar_app_get_state(cli->app);
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE, NULL };
	BusbarRenderOptions render;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;

	options.filter = cli->rest;
	options.device = cli->rest;
	options.show_all = cli->options->show_all || busbar_config_get_bool(busbar_app_get_config(cli->app), "general.show_all");
	options.show_ids = cli->options->show_ids;
	options.sort = cli->options->sort;
	fill_render(cli, &render);
	text = cli->command != NULL ? busbar_report_render(state, &options, &render)
	                            : busbar_page_render(cli->page, state, &options, &render, &error);
	if (text == NULL)
	{
		fail(cli, EXIT_ISSUES, error);
		return;
	}
	/* so that `busbar issues && ...` means "all is well" */
	if (cli->command == NULL && cli->page == BUSBAR_PAGE_ISSUES)
	{
		g_autoptr(BusbarDocument) document = busbar_page_build(cli->page, state, &options, NULL);

		if (((const BusbarBlock *)g_ptr_array_index(document->blocks, 0))->kind == BUSBAR_BLOCK_LIST)
			cli->status = EXIT_ISSUES;
	}
	write_and_quit(cli, text);
}

static void
on_fleet(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;

	if (busbar_app_sync_fleet_finish(BUSBAR_APP(source), result, &error))
		show_page(cli);
	else
		fail(cli, EXIT_ISSUES, error);
}

/* ── commands ────────────────────────────────────────────────────────── */

static void
run_themes(
	Cli *cli
){
	GListModel *themes = busbar_app_get_themes(cli->app);
	g_autoptr(BusbarDocument) document = busbar_document_new("Themes");
	BusbarBlock *table = busbar_document_add_table(document, "Name|Label|Variant|From");
	BusbarRenderOptions render;
	g_autofree gchar *text = NULL;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(themes); i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(themes, i);
		BusbarThemeVariant variant = busbar_theme_get_variant(theme);
		BusbarRow *row = busbar_block_add_row(table, NULL);

		busbar_row_add_cell(row, busbar_theme_get_name(theme), BUSBAR_TONE_ACCENT);
		busbar_row_add_cell(row, busbar_theme_get_label(theme), BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, variant == BUSBAR_THEME_LIGHT ? "light" : variant == BUSBAR_THEME_DARK ? "dark" : "follows the desktop",
		                    BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, busbar_theme_is_user_theme(theme) ? "your themes folder" : "built in", BUSBAR_TONE_DIM);
	}
	fill_render(cli, &render);
	text = busbar_document_to_text(document, render.width, render.color, render.theme);
	write_and_quit(cli, text);
}

static void
on_configured(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_configure_finish(BUSBAR_APP(source), result, &error);

	finish_change((Cli *)user_data, worked, error);
}

/* config | config get KEY | config set KEY VALUE | config path */
static void
run_config(
	Cli *cli
){
	BusbarConfig *config = busbar_app_get_config(cli->app);
	guint n = g_strv_length(cli->words);
	const gchar *what = n > 0 ? cli->words[0] : "";
	g_autofree gchar *text = NULL;

	if (n == 0)
		text = busbar_config_to_yaml(config);
	else if (n == 1 && strcmp(what, "path") == 0)
		text = g_strdup_printf("%s\n", busbar_app_get_config_path(cli->app));
	else if (n == 2 && strcmp(what, "get") == 0)
	{
		const BusbarConfigKey *keys;
		guint count;
		guint i;

		keys = busbar_config_get_keys(&count);
		for (i = 0; i < count && text == NULL; i++)
			if (strcmp(keys[i].name, cli->words[1]) == 0)
				text = g_strdup_printf("%s\n", busbar_config_get_text(config, cli->words[1]));
		if (text == NULL)
		{
			g_printerr("busbar: there is no setting \"%s\". `busbar config` lists them.\n", cli->words[1]);
			cli->status = EXIT_USAGE;
			g_main_loop_quit(cli->loop);
			return;
		}
	}
	else if (n == 3 && strcmp(what, "set") == 0)
	{
		cli->said = g_strdup_printf("%s is now %s\n", cli->words[1], *cli->words[2] != '\0' ? cli->words[2] : "empty");
		busbar_app_configure_async(cli->app, cli->words[1], cli->words[2], NULL, on_configured, cli);
		return;
	}
	else
	{
		g_printerr("busbar: usage: %s\n", cli->command->usage);
		cli->status = EXIT_USAGE;
		g_main_loop_quit(cli->loop);
		return;
	}
	write_and_quit(cli, text);
}

static void
on_renamed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_rename_finish(BUSBAR_APP(source), result, &error);

	finish_change((Cli *)user_data, worked, error);
}

static void
run_name(
	Cli *cli
){
	g_autofree gchar *name = g_strjoinv(" ", cli->words + 1);

	cli->said = *name != '\0' ? g_strdup_printf("%s is now called %s\n", cli->words[0], name)
	                          : g_strdup_printf("%s has its own name again\n", cli->words[0]);
	busbar_app_rename_async(cli->app, cli->words[0], name, NULL, on_renamed, cli);
}

static void
on_placed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = busbar_app_place_finish(BUSBAR_APP(source), result, &error);

	finish_change((Cli *)user_data, worked, error);
}

static void
run_place(
	Cli *cli
){
	BusbarPlacement place;

	if (!busbar_placement_from_name(cli->words[1], &place))
	{
		g_printerr("busbar: a place is back, front, side, internal or auto, not \"%s\"\n", cli->words[1]);
		cli->status = EXIT_USAGE;
		g_main_loop_quit(cli->loop);
		return;
	}
	cli->said = place != BUSBAR_PLACEMENT_UNKNOWN ? g_strdup_printf("The port of %s is noted as %s\n", cli->words[0], cli->words[1])
	                                              : g_strdup_printf("The place of %s is found out again\n", cli->words[0]);
	busbar_app_place_async(cli->app, cli->words[0], place, NULL, on_placed, cli);
}

static void
on_opened(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	gboolean worked = g_app_info_launch_default_for_uri_finish(result, &error);

	(void)source;
	finish_change((Cli *)user_data, worked, error);
}

static void
run_search(
	Cli *cli
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *uri = busbar_app_get_search_uri(cli->app, cli->rest, &error);

	if (uri == NULL)
	{
		fail(cli, EXIT_ISSUES, error);
		return;
	}
	cli->said = g_strdup_printf("%s\n", uri);
	if (cli->options->open)
		g_app_info_launch_default_for_uri_async(uri, NULL, NULL, on_opened, cli);
	else
		write_and_quit(cli, cli->said);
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

	finish_change((Cli *)user_data, worked, error);
}

static void
eject_now(
	Cli *cli
){
	busbar_app_eject_async(cli->app, cli->rest, NULL, on_ejected, cli);
}

/* The answer to the question.  The terminal hands over whole lines, so
 * once there is something to read this does not wait. */
static gboolean
on_answer(
	gint         fd,
	GIOCondition condition,
	gpointer     user_data
){
	Cli *cli = (Cli *)user_data;
	gchar answer[64];
	gssize n = read(fd, answer, sizeof answer);

	(void)condition;
	if (n > 0 && (answer[0] == 'y' || answer[0] == 'Y'))
		eject_now(cli);
	else
	{
		g_printerr("Nothing was done.\n");
		cli->status = EXIT_ISSUES;
		g_main_loop_quit(cli->loop);
	}
	return G_SOURCE_REMOVE;
}

static void
run_eject(
	Cli *cli
){
	g_autoptr(GError) error = NULL;
	const BusbarDevice *device = busbar_snapshot_find_device(busbar_app_get_state(cli->app)->snapshot, cli->rest, &error);

	if (device == NULL)
	{
		fail(cli, EXIT_ISSUES, error);
		return;
	}
	cli->said = g_strdup_printf("%s can be unplugged\n", device->name);
	/* what cannot be ejected needs no question */
	if (cli->options->yes || !device->is_removable)
		eject_now(cli);
	else if (!isatty(STDIN_FILENO))
	{
		g_printerr("busbar: nobody to ask: use --yes to eject %s\n", device->name);
		cli->status = EXIT_USAGE;
		g_main_loop_quit(cli->loop);
	}
	else
	{
		g_printerr("Unmount and turn off %s (%s)? [y/N] ", device->name, device->block != NULL ? device->block : "?");
		g_unix_fd_add(STDIN_FILENO, G_IO_IN | G_IO_HUP, on_answer, cli);
	}
}

/* ── watch ───────────────────────────────────────────────────────────── */

static void
on_line_written(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;

	(void)source;
	/* whoever read this has gone */
	if (!busbar_output_write_finish(result, &error))
		g_main_loop_quit(cli->loop);
}

static gchar *
describe_event(
	Cli               *cli,
	const BusbarEvent *event
){
	g_autoptr(GDateTime) when = g_date_time_new_from_unix_local(event->at);
	g_autofree gchar *time = when != NULL ? g_date_time_format(when, "%H:%M:%S") : NULL;
	g_autoptr(BusbarDocument) document = NULL;
	BusbarBlock *table;
	BusbarRow *row;

	if (cli->format == BUSBAR_FORMAT_JSON)
	{
		g_autofree gchar *line = busbar_event_to_json(event);

		return g_strconcat(line, "\n", NULL);
	}
	/* through a document, which cleans what a device calls itself */
	document = busbar_document_new("");
	table = busbar_document_add_block(document, BUSBAR_BLOCK_FACTS);
	row = busbar_block_add_row(table, NULL);
	busbar_row_add_cell(row, time, BUSBAR_TONE_DIM);
	{
		g_autofree gchar *text = g_strdup_printf("%s: %s%s%s%s", busbar_event_kind_get_label(event->kind), event->name,
		                                         event->detail != NULL ? " (" : "", event->detail != NULL ? event->detail : "",
		                                         event->detail != NULL ? ")" : "");

		busbar_row_add_cell(row, text, event->kind == BUSBAR_EVENT_DROPOUT ? BUSBAR_TONE_BAD
		                             : event->kind == BUSBAR_EVENT_CONNECTED ? BUSBAR_TONE_GOOD : BUSBAR_TONE_NORMAL);
	}
	return busbar_document_to_text(document, 0, use_color(), busbar_app_get_theme(cli->app));
}

/* Prints what the log has gained, whoever wrote it. */
static void
on_changed(
	BusbarApp *app,
	gpointer   user_data
){
	Cli *cli = (Cli *)user_data;
	BusbarState *state = busbar_app_get_state(app);
	g_autoptr(GString) text = g_string_new(NULL);
	guint first;
	guint i;

	if (state == NULL)
		return;
	for (first = state->events->len; first > 0 && cli->started; first--)
	{
		g_autofree gchar *line = busbar_event_to_json((const BusbarEvent *)g_ptr_array_index(state->events, first - 1));

		if (g_strcmp0(line, cli->last) == 0)
			break;
	}
	for (i = first; i < state->events->len; i++)
	{
		g_autofree gchar *line = describe_event(cli, (const BusbarEvent *)g_ptr_array_index(state->events, i));

		g_string_append(text, line);
	}
	if (state->events->len > 0)
	{
		g_free(cli->last);
		cli->last = busbar_event_to_json((const BusbarEvent *)g_ptr_array_index(state->events, state->events->len - 1));
	}
	if (!cli->started && !cli->options->quiet)
		g_printerr("Watching %u devices. Ctrl-C ends it.\n", state->snapshot->devices->len);
	cli->started = TRUE;
	if (text->len > 0 && !cli->options->quiet)
		busbar_output_write_async(NULL, text->str, NULL, on_line_written, cli);
}

static gboolean
on_signal(
	gpointer user_data
){
	g_main_loop_quit(((Cli *)user_data)->loop);
	return G_SOURCE_CONTINUE;
}

static void
run_watch(
	Cli *cli
){
	g_signal_connect(cli->app, "changed", G_CALLBACK(on_changed), cli);
	g_unix_signal_add(SIGINT, on_signal, cli);
	g_unix_signal_add(SIGTERM, on_signal, cli);
	busbar_app_start_watching(cli->app);
}

/* ── mcp ─────────────────────────────────────────────────────────────── */

static void
on_served(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;

	if (!busbar_mcp_serve_finish(BUSBAR_APP(source), result, &error) && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
	{
		g_printerr("busbar: %s\n", error->message);
		cli->status = EXIT_ISSUES;
	}
	g_main_loop_quit(cli->loop);
}

static gboolean
on_stop(
	gpointer user_data
){
	g_cancellable_cancel((GCancellable *)user_data);
	return G_SOURCE_CONTINUE;
}

static void
run_mcp(
	Cli *cli
){
	g_autoptr(GInputStream) input = g_unix_input_stream_new(STDIN_FILENO, FALSE);
	g_autoptr(GOutputStream) output = g_unix_output_stream_new(STDOUT_FILENO, FALSE);

	g_autoptr(GCancellable) stop = g_cancellable_new();

	g_unix_signal_add_full(G_PRIORITY_DEFAULT, SIGINT, on_stop, g_object_ref(stop), g_object_unref);
	g_unix_signal_add_full(G_PRIORITY_DEFAULT, SIGTERM, on_stop, g_object_ref(stop), g_object_unref);
	busbar_mcp_serve_async(cli->app, input, output, stop, on_served, cli);
}

/* ── the command line ────────────────────────────────────────────────── */

static const Command commands[] =
{
	{ "report", 0, TRUE, show_page, "busbar report [FILTER...]" },
	{ "watch", 0, FALSE, run_watch, "busbar watch" },
	{ "eject", 1, TRUE, run_eject, "busbar eject DEVICE" },
	{ "name", 2, TRUE, run_name, "busbar name DEVICE NAME; \"\" gives it its own name back" },
	{ "place", 2, TRUE, run_place, "busbar place DEVICE back|front|side|internal|auto" },
	{ "search", 1, TRUE, run_search, "busbar search DEVICE [--open]" },
	{ "themes", 0, FALSE, run_themes, "busbar themes" },
	{ "mcp", 0, FALSE, run_mcp, "busbar mcp" },
	{ "config", 0, FALSE, run_config, "busbar config [get KEY | set KEY VALUE | path]" }
};

/* What the words ask for.  FALSE when they make no sense. */
static gboolean
parse(
	Cli *cli
){
	static gchar *none[] = { NULL };
	gchar **words = cli->options->words != NULL ? cli->options->words : none;
	guint i;

	cli->page = BUSBAR_PAGE_SUMMARY;
	cli->words = words;
	for (i = 0; words[0] != NULL && i < G_N_ELEMENTS(commands); i++)
		if (strcmp(words[0], commands[i].name) == 0)
			cli->command = &commands[i];
	if (cli->command != NULL || busbar_page_from_name(words[0], &cli->page))
		cli->words = words + 1;
	else if (words[0] != NULL)
	{
		/* a filter needs no command: `busbar is:slow` lists what is slow */
		if (strchr(words[0], ':') == NULL)
		{
			g_printerr("busbar: there is no command \"%s\". Try: busbar --help\n", words[0]);
			return FALSE;
		}
		cli->page = BUSBAR_PAGE_DEVICES;
	}
	cli->rest = g_strjoinv(" ", cli->words);
	if (cli->command != NULL && g_strv_length(cli->words) < cli->command->least)
	{
		g_printerr("busbar: usage: %s\n", cli->command->usage);
		return FALSE;
	}
	if (cli->command == NULL && cli->page == BUSBAR_PAGE_DEVICE && *cli->rest == '\0')
	{
		g_printerr("busbar: which device? Give a name or an id from `busbar list`.\n");
		return FALSE;
	}

	/* the format asked for, or the output file's, or text */
	cli->format = BUSBAR_FORMAT_TEXT;
	if (cli->options->format != NULL)
	{
		if (!busbar_format_from_name(cli->options->format, &cli->format))
		{
			g_printerr("busbar: there is no format \"%s\". There are: text, md, org, html, json, yaml, csv\n", cli->options->format);
			return FALSE;
		}
	}
	else if (cli->options->output != NULL)
	{
		const gchar *dot = strrchr(cli->options->output, '.');

		if (dot != NULL)
			(void)busbar_format_from_name(dot + 1, &cli->format);
	}
	return TRUE;
}

static void
on_refreshed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;

	if (!busbar_app_refresh_finish(BUSBAR_APP(source), result, &error))
		fail(cli, EXIT_ISSUES, error);
	else if (cli->command != NULL)
		cli->command->run(cli);
	else if (cli->page == BUSBAR_PAGE_FLEET)
		busbar_app_sync_fleet_async(cli->app, NULL, on_fleet, cli);
	else
		show_page(cli);
}

/* The first step, from inside the main loop: a command that fails at once
 * ends the loop, which only works on one that runs. */
static gboolean
on_start(
	gpointer user_data
){
	Cli *cli = (Cli *)user_data;

	if (cli->command != NULL && !cli->command->scans)
		cli->command->run(cli);
	else
		busbar_app_refresh_async(cli->app, NULL, on_refreshed, cli);
	return G_SOURCE_REMOVE;
}

/**
 * busbar_cli_run:
 * @app: a loaded app
 * @options: the parsed command line
 *
 * Returns: the program's exit status
 */
int
busbar_cli_run(
	BusbarApp           *app,
	const ClientOptions *options
){
	Cli cli;

	memset(&cli, 0, sizeof cli);
	cli.app = app;
	cli.options = options;
	if (parse(&cli))
	{
		cli.loop = g_main_loop_new(NULL, FALSE);
		g_idle_add(on_start, &cli);
		g_main_loop_run(cli.loop);
		busbar_app_stop_watching(app);
		g_signal_handlers_disconnect_by_data(app, &cli);
		g_main_loop_unref(cli.loop);
	}
	else
		cli.status = EXIT_USAGE;
	g_free(cli.rest);
	g_free(cli.said);
	g_free(cli.last);
	return cli.status;
}
