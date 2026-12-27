/* busbar-client.h - what main() hands to the backend it picked
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_CLIENT_H
#define BUSBAR_CLIENT_H

#include <busbar.h>

/* Exit statuses, the same for every command. */
#define EXIT_DONE   (0)	/* it worked */
#define EXIT_ISSUES (1)	/* `issues` found some, or something failed */
#define EXIT_USAGE  (2)	/* the command line makes no sense */

typedef struct
{
	const gchar  *format;	/* NULL when not given */
	const gchar  *output;	/* NULL for stdout */
	const gchar  *sort;	/* a column, or -column */
	const gchar  *theme;	/* NULL when not given */
	gboolean      show_all;
	gboolean      show_ids;
	gboolean      yes;	/* do not ask */
	gboolean      quiet;
	gboolean      open;	/* open the browser */
	gchar       **words;	/* the command and what follows it */
} ClientOptions;

/* Each runs until it is done and returns the exit status.  @app is loaded
 * already: its settings and themes are there. */
int
busbar_cli_run(
	BusbarApp           *app,
	const ClientOptions *options
);

/* Only in a build with TUI=1. */
int
busbar_tui_run(
	BusbarApp           *app,
	const ClientOptions *options
);

/* Only in a build with GTK=1. */
int
busbar_gtk_run(
	BusbarApp           *app,
	const ClientOptions *options
);

gboolean
client_parse_page(
	const ClientOptions  *options,
	BusbarPage           *page,
	gchar               **device,
	gchar               **filter
);

#endif /* BUSBAR_CLIENT_H */
