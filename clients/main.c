/* main.c - the busbar command: options, and which frontend runs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-client.h"

#include <locale.h>
#include <signal.h>
#include <string.h>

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
	{ "all", 'a', 0, G_OPTION_ARG_NONE, &options.show_all, "List hubs and controllers too", NULL },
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
		"  report     Every page in one document\n"
		"  themes     The colour themes there are\n"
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
	else if (opt_backend == NULL || strcmp(opt_backend, "cli") == 0)
		status = busbar_cli_run(&options);
	else
	{
		g_printerr("busbar: this build has no backend \"%s\". It has: cli\n", opt_backend);
		status = EXIT_USAGE;
	}
	g_strfreev(options.words);
	g_free(opt_backend);
	return status;
}
