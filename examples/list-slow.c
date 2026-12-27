/* list-slow.c - the smallest useful program with libbusbar
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * gcc -std=gnu89 list-slow.c -o list-slow $(pkg-config --cflags --libs busbar-1.0)
 */

#include <busbar.h>

static void
on_scanned(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(BusbarSnapshot) snapshot = busbar_probe_scan_finish(BUSBAR_PROBE(source), result, &error);
	g_autoptr(BusbarState) state = NULL;
	guint i;

	if (snapshot == NULL)
		g_printerr("%s\n", error->message);
	else
	{
		state = busbar_state_new(snapshot, NULL, NULL);
		for (i = 0; i < state->issues->len; i++)
			g_print("%s\n", ((const BusbarIssue *)g_ptr_array_index(state->issues, i))->title);
	}
	g_main_loop_quit((GMainLoop *)user_data);
}

int
main(void)
{
	g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
	g_autoptr(BusbarProbe) probe = busbar_probe_new(NULL);

	busbar_probe_scan_async(probe, NULL, on_scanned, loop);
	g_main_loop_run(loop);
	return 0;
}
