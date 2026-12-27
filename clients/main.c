/* main.c - the busbar command: options, and which frontend runs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-client.h"

#include <locale.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#ifdef BUSBAR_HAVE_GTK
#define BACKEND_GTK ", gtk"
#else
#define BACKEND_GTK ""
#endif
#ifdef BUSBAR_HAVE_TUI
#define BACKEND_TUI ", tui"
#else
#define BACKEND_TUI ""
#endif

static gboolean opt_version = FALSE;
static gboolean opt_license = FALSE;
static gchar *opt_backend = NULL;
static ClientOptions options;

static const GOptionEntry entries[] =
{
	{ "backend", 'b', 0, G_OPTION_ARG_STRING, &opt_backend, "Which client to run: cli (default), tui or gtk", "NAME" },
	{ "format", 'f', 0, G_OPTION_ARG_STRING, &options.format, "text, md, org, html, json, yaml or csv", "FORMAT" },
	{ "output", 'o', 0, G_OPTION_ARG_FILENAME, &options.output, "Write to FILE; its ending picks the format", "FILE" },
	{ "theme", 0, 0, G_OPTION_ARG_STRING, &options.theme, "Colours to use; see `busbar themes`", "NAME" },
	{ "sort", 's', 0, G_OPTION_ARG_STRING, &options.sort, "Sort by a column; -COLUMN for the largest first", "COLUMN" },
	{ "all", 'a', 0, G_OPTION_ARG_NONE, &options.show_all, "List hubs and controllers too", NULL },
	{ "yes", 'y', 0, G_OPTION_ARG_NONE, &options.yes, "Eject without asking", NULL },
	{ "quiet", 'q', 0, G_OPTION_ARG_NONE, &options.quiet, "Print nothing but errors", NULL },
	{ "open", 0, 0, G_OPTION_ARG_NONE, &options.open, "With `search`: open the browser", NULL },
	{ "ids", 0, 0, G_OPTION_ARG_NONE, &options.show_ids, "Show serial numbers and addresses", NULL },
	{ G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &options.words, NULL, NULL },
	{ "version", 0, 0, G_OPTION_ARG_NONE, &opt_version, "Print the version", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license, "Print the license", NULL },
	{ NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL }
};

static const gchar license_text[] =
	"busbar - what is plugged into this computer, and whether it runs at full speed\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"\n"
	"This program is free software: you can redistribute it and/or modify it under\n"
	"the terms of the GNU Affero General Public License as published by the Free\n"
	"Software Foundation, either version 3 of the License, or (at your option) any\n"
	"later version. It comes with ABSOLUTELY NO WARRANTY. The full text is at\n"
	"<https://www.gnu.org/licenses/agpl-3.0.html>.\n"
	"\n"
	"The rules that judge a link, and their wording, are derived from Plugged,\n"
	"Copyright (C) 2026 Plugged contributors, under the same license.\n";

/* The commands come from the library's list of pages, so help never lags. */
static gchar *
describe_commands(void)
{
	GString *text = g_string_new("Commands:\n");
	guint i;

	for (i = 0; i < BUSBAR_N_PAGES; i++)
		g_string_append_printf(text, "  %-10s %s\n", i == BUSBAR_PAGE_DEVICES ? "list" : busbar_page_get_name((BusbarPage)i),
		                       busbar_page_get_description((BusbarPage)i));
	g_string_append(text,
		"\n"
		"  report     Every page in one document\n"
		"  watch      Print and record what is plugged in and out, until Ctrl-C\n"
		"  eject      Unmount a removable drive and turn it off: eject DEVICE\n"
		"  name       Give a device a name of your own: name DEVICE NAME\n"
		"  place      Say where a device's port is: place DEVICE back|front|side|internal|auto\n"
		"  search     Where to read about a device; --open goes there\n"
		"  themes     The colour themes there are\n"
		"  mcp        Answer an AI agent on standard input and output, read-only\n"
		"  config     The settings: config [get KEY | set KEY VALUE | path]\n"
		"\n"
		"Filters:\n");
	g_string_append(text, busbar_query_get_help());
	g_string_append(text,
		"\n"
		"Exit status:\n"
		"  0 done, 1 `issues` found some or something failed, 2 wrong usage\n"
		"\n"
		"Examples:\n"
		"  busbar                               counts, and what is worth a look\n"
		"  busbar list bus:usb                  everything on USB\n"
		"  busbar is:slow                       what runs below its best\n"
		"  busbar device \"990 PRO\"              one device in full\n"
		"  busbar ports is:free -f json         free ports, for a script\n"
		"  busbar report -o report.html --theme nord\n"
		"  busbar issues && echo all is well\n");
	return g_string_free_and_steal(text);
}

/* Waits for the settings.  The main loop turns meanwhile. */
typedef struct
{
	GMainLoop *loop;
	gboolean   worked;
} Load;

static void
on_loaded(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Load *load = (Load *)user_data;
	g_autoptr(GError) error = NULL;

	load->worked = busbar_app_load_finish(BUSBAR_APP(source), result, &error);
	if (!load->worked)
		g_printerr("busbar: %s\n", error->message);
	g_main_loop_quit(load->loop);
}

static int
run(void)
{
	/* a folder to read instead of this computer, for tests and bug reports */
	g_autoptr(BusbarApp) app = busbar_app_new(g_getenv("BUSBAR_ROOT"));
	g_autoptr(GError) error = NULL;
	const gchar *backend = opt_backend;
	Load load;

	load.loop = g_main_loop_new(NULL, FALSE);
	busbar_app_load_async(app, NULL, on_loaded, &load);
	g_main_loop_run(load.loop);
	g_main_loop_unref(load.loop);
	if (!load.worked)
		return EXIT_ISSUES;
	if (options.theme != NULL && !busbar_app_set_theme(app, options.theme, &error))
	{
		g_printerr("busbar: %s\n", error->message);
		return EXIT_USAGE;
	}
	/* a command is always answered here; only a bare `busbar` in a terminal
	 * follows the setting */
	if (backend == NULL)
		backend = options.words == NULL && options.format == NULL && options.output == NULL && isatty(STDOUT_FILENO)
		        ? busbar_config_get_text(busbar_app_get_config(app), "general.backend") : "cli";
	if (strcmp(backend, "cli") == 0)
		return busbar_cli_run(app, &options);
#ifdef BUSBAR_HAVE_GTK
	if (strcmp(backend, "gtk") == 0)
		return busbar_gtk_run(app, &options);
#endif
#ifdef BUSBAR_HAVE_TUI
	if (strcmp(backend, "tui") == 0)
	{
		if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO))
			return busbar_tui_run(app, &options);
		g_printerr("busbar: the terminal interface needs a terminal\n");
		return EXIT_USAGE;
	}
#endif
	g_printerr("busbar: this build has no backend \"%s\". It has: cli" BACKEND_TUI BACKEND_GTK "\n", backend);
	return EXIT_USAGE;
}

int
main(
	int    argc,
	char **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *description = describe_commands();
	int status = EXIT_DONE;

	setlocale(LC_ALL, "");
	/* a closed pipe is an error to handle, not a reason to die */
	signal(SIGPIPE, SIG_IGN);
	context = g_option_context_new("[COMMAND] [FILTER...]");
	g_option_context_set_summary(context, "See what is plugged in, and whether it runs at full speed.");
	g_option_context_set_description(context, description);
	g_option_context_add_main_entries(context, entries, NULL);
	if (!g_option_context_parse(context, &argc, &argv, &error))
	{
		g_printerr("busbar: %s\nTry: busbar --help\n", error->message);
		return EXIT_USAGE;
	}
	if (opt_version)
		g_print("busbar %s\n", busbar_get_version_string());
	else if (opt_license)
		g_print("%s", license_text);
	else
		status = run();
	g_strfreev(options.words);
	g_free(opt_backend);
	return status;
}
