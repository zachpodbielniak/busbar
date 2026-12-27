/* busbar-cli.c - the command line client: one question, one answer
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Presentation only.  Every query is a page of the library's, drawn by
 * one of its renderers.  The work is a chain of asynchronous steps under
 * one main loop: list the themes, scan, render, write.
 */

#include "busbar-client.h"

#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef struct
{
	const ClientOptions *options;
	GMainLoop           *loop;
	BusbarProbe         *probe;
	BusbarTheme         *theme;
	BusbarPage           page;
	gboolean             is_report;
	gboolean             is_themes;
	gchar               *filter;
	BusbarFormat         format;
	int                  status;
} Cli;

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

/* ── the steps, last first ───────────────────────────────────────────── */

static void
on_written(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;

	(void)source;
	if (busbar_output_write_finish(result, &error))
		g_main_loop_quit(cli->loop);
	else if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_BROKEN_PIPE))
		g_main_loop_quit(cli->loop);	/* `busbar list | head` has seen enough */
	else
		fail(cli, EXIT_ISSUES, error);
}

static void
write_text(
	Cli         *cli,
	const gchar *text
){
	busbar_output_write_async(cli->options->output, text, NULL, on_written, cli);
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
	render->theme = cli->theme;
}

static void
on_scanned(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;
	g_autoptr(BusbarSnapshot) snapshot = busbar_probe_scan_finish(BUSBAR_PROBE(source), result, &error);
	g_autoptr(BusbarState) state = NULL;
	g_autofree gchar *text = NULL;
	BusbarPageOptions options = { NULL, NULL, FALSE, FALSE };
	BusbarRenderOptions render;

	if (snapshot == NULL)
	{
		fail(cli, EXIT_ISSUES, error);
		return;
	}
	state = busbar_state_new(snapshot, NULL);
	options.filter = cli->filter;
	options.device = cli->filter;
	options.show_all = cli->options->show_all;
	options.show_ids = cli->options->show_ids;
	fill_render(cli, &render);
	text = cli->is_report ? busbar_report_render(state, &options, &render)
	                      : busbar_page_render(cli->page, state, &options, &render, &error);
	if (text == NULL)
	{
		fail(cli, EXIT_ISSUES, error);
		return;
	}
	/* so that `busbar issues && ...` means "all is well" */
	if (!cli->is_report && cli->page == BUSBAR_PAGE_ISSUES)
	{
		g_autoptr(BusbarDocument) document = busbar_page_build(cli->page, state, &options, NULL);
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(document->blocks, 0);

		if (block->kind == BUSBAR_BLOCK_LIST)
			cli->status = EXIT_ISSUES;
	}
	write_text(cli, text);
}

static void
write_themes(
	Cli        *cli,
	GListModel *themes
){
	g_autoptr(BusbarDocument) document = busbar_document_new("Themes");
	BusbarBlock *table = busbar_document_add_table(document, "Name|Label|Variant|From");
	g_autofree gchar *text = NULL;
	BusbarRenderOptions render;
	guint i;

	for (i = 0; i < g_list_model_get_n_items(themes); i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(themes, i);
		BusbarThemeVariant variant = busbar_theme_get_variant(theme);
		BusbarRow *row = busbar_block_add_row(table, NULL);

		busbar_row_add_cell(row, busbar_theme_get_name(theme), BUSBAR_TONE_ACCENT);
		busbar_row_add_cell(row, busbar_theme_get_label(theme), BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, variant == BUSBAR_THEME_LIGHT ? "light" : variant == BUSBAR_THEME_DARK ? "dark" : "follows the desktop", BUSBAR_TONE_DIM);
		busbar_row_add_cell(row, busbar_theme_is_user_theme(theme) ? "your themes folder" : "built in", BUSBAR_TONE_DIM);
	}
	fill_render(cli, &render);
	text = busbar_document_to_text(document, render.width, render.color, render.theme);
	write_text(cli, text);
}

static void
on_themes(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Cli *cli = (Cli *)user_data;
	g_autoptr(GError) error = NULL;
	g_autoptr(GListModel) themes = busbar_theme_list_finish(result, &error);
	guint i;

	(void)source;
	if (themes == NULL)
	{
		fail(cli, EXIT_ISSUES, error);
		return;
	}
	for (i = 0; cli->options->theme != NULL && i < g_list_model_get_n_items(themes); i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(themes, i);

		if (strcmp(busbar_theme_get_name(theme), cli->options->theme) == 0)
			g_set_object(&cli->theme, theme);
	}
	if (cli->options->theme != NULL && cli->theme == NULL)
	{
		g_set_error(&error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND, "There is no theme \"%s\". Try: busbar themes", cli->options->theme);
		fail(cli, EXIT_USAGE, error);
		return;
	}
	if (cli->is_themes)
		write_themes(cli, themes);
	else
		busbar_probe_scan_async(cli->probe, NULL, on_scanned, cli);
}

/* ── the command line ────────────────────────────────────────────────── */

/* What the words ask for.  FALSE when they make no sense. */
static gboolean
parse(
	Cli *cli
){
	gchar **words = cli->options->words;
	const gchar *command = words != NULL ? words[0] : NULL;
	gboolean known = TRUE;

	cli->page = BUSBAR_PAGE_SUMMARY;
	if (command == NULL)
		known = FALSE;
	else if (strcmp(command, "report") == 0)
		cli->is_report = TRUE;
	else if (strcmp(command, "themes") == 0)
		cli->is_themes = TRUE;
	else if (!busbar_page_from_name(command, &cli->page))
	{
		/* a filter needs no command: `busbar is:slow` lists what is slow */
		if (strchr(command, ':') == NULL)
		{
			g_printerr("busbar: there is no command \"%s\". Try: busbar --help\n", command);
			return FALSE;
		}
		cli->page = BUSBAR_PAGE_DEVICES;
		known = FALSE;
	}
	cli->filter = command != NULL ? g_strjoinv(" ", words + (known ? 1 : 0)) : g_strdup("");
	if (cli->page == BUSBAR_PAGE_DEVICE && *cli->filter == '\0')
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
	if (cli->is_themes && cli->format != BUSBAR_FORMAT_TEXT)
	{
		g_printerr("busbar: `themes` is written as text only.\n");
		return FALSE;
	}
	return TRUE;
}

/**
 * busbar_cli_run:
 * @options: the parsed command line
 *
 * Returns: the program's exit status
 */
int
busbar_cli_run(
	const ClientOptions *options
){
	Cli cli;

	memset(&cli, 0, sizeof cli);
	cli.options = options;
	if (!parse(&cli))
	{
		g_free(cli.filter);
		return EXIT_USAGE;
	}
	cli.loop = g_main_loop_new(NULL, FALSE);
	cli.probe = busbar_probe_new(g_getenv("BUSBAR_ROOT"));
	if (options->theme != NULL || cli.is_themes)
		busbar_theme_list_async(NULL, NULL, on_themes, &cli);
	else
		busbar_probe_scan_async(cli.probe, NULL, on_scanned, &cli);
	g_main_loop_run(cli.loop);

	g_clear_object(&cli.theme);
	g_object_unref(cli.probe);
	g_main_loop_unref(cli.loop);
	g_free(cli.filter);
	return cli.status;
}
