/* main.c - the busbar command: options, and which frontend runs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <busbar.h>
#include <locale.h>

static gboolean opt_version = FALSE;
static gboolean opt_license = FALSE;

static const GOptionEntry entries[] =
{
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

int
main(
	int    argc,
	char **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;

	setlocale(LC_ALL, "");
	context = g_option_context_new("[COMMAND]");
	g_option_context_set_summary(context, "See what is plugged in, and whether it runs at full speed.");
	g_option_context_set_description(context, "Examples:\n  busbar --version\n  busbar --license\n");
	g_option_context_add_main_entries(context, entries, NULL);
	if (!g_option_context_parse(context, &argc, &argv, &error))
	{
		g_printerr("busbar: %s\nTry: busbar --help\n", error->message);
		return 2;
	}
	if (opt_version)
		g_print("busbar %s\n", busbar_get_version_string());
	else if (opt_license)
		g_print("%s", license_text);
	else
	{
		g_printerr("busbar: no commands yet in this version. Try: busbar --help\n");
		return 2;
	}
	return 0;
}
