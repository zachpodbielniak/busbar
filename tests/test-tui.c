/* test-tui.c - types into the terminal client and reads its screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The client runs on a pseudo-terminal.  Its output is kept as it comes,
 * escape sequences and all; a redraw (Ctrl-L) before looking makes sure
 * that every word on the screen is in it.
 */

#include "busbar-fixture.h"

#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <utmp.h>

typedef struct
{
	gint     fd;
	pid_t    pid;
	GString *seen;
} Terminal;

static gchar *root;

static Terminal
open_terminal(
	const gchar *words,
	gushort      rows,
	gushort      columns
){
	Terminal t;
	struct winsize size;

	memset(&size, 0, sizeof size);
	size.ws_row = rows;
	size.ws_col = columns;
	t.seen = g_string_new(NULL);
	t.pid = forkpty(&t.fd, NULL, NULL, &size);
	g_assert_cmpint(t.pid, >=, 0);
	if (t.pid == 0)
	{
		g_autofree gchar *command = g_strdup_printf("exec %s -b tui %s", BUSBAR_TEST_BINARY, words);

		g_setenv("TERM", "xterm-256color", TRUE);
		execl("/bin/sh", "sh", "-c", command, (gchar *)NULL);
		_exit(127);
	}
	return t;
}

/* Reads until nothing has come for a moment, or @wanted has. */
static gboolean
wait_for(
	Terminal    *t,
	const gchar *wanted,
	gint         patience
){
	gint64 end = g_get_monotonic_time() + (gint64)patience * 1000;

	while (g_get_monotonic_time() < end)
	{
		struct pollfd p = { t->fd, POLLIN, 0 };
		gchar buffer[4096];
		gssize n;

		if (wanted != NULL && strstr(t->seen->str, wanted) != NULL)
			return TRUE;
		if (poll(&p, 1, 50) <= 0)
			continue;
		n = read(t->fd, buffer, sizeof buffer);
		if (n <= 0)
			break;
		g_string_append_len(t->seen, buffer, n);
	}
	return wanted == NULL || strstr(t->seen->str, wanted) != NULL;
}

/* Types @text, and looks for @wanted on what is drawn from then on. */
static void
type(
	Terminal    *t,
	const gchar *text,
	const gchar *wanted
){
	g_string_truncate(t->seen, 0);
	g_assert_cmpint(write(t->fd, text, strlen(text)), ==, (gssize)strlen(text));
	if (!wait_for(t, wanted, 5000))
		g_error("no \"%s\" after typing \"%s\" in: %s", wanted, text, t->seen->str);
}

static void
quit(
	Terminal    *t,
	const gchar *keys
){
	gint status = 0;
	gint i;

	if (keys != NULL)
		g_assert_cmpint(write(t->fd, keys, strlen(keys)), ==, (gssize)strlen(keys));
	for (i = 0; i < 200 && waitpid(t->pid, &status, WNOHANG) == 0; i++)
		(void)wait_for(t, NULL, 50);
	g_assert_cmpint(i, <, 200);
	g_assert_true(WIFEXITED(status));
	g_assert_cmpint(WEXITSTATUS(status), ==, 0);
	close(t->fd);
	g_string_free(t->seen, TRUE);
}

/* Every page is on the list, and every action has a key. */
static void
test_parity(void)
{
	Terminal t = open_terminal("", 45, 160);
	guint i;

	g_assert_true(wait_for(&t, "Fleet", 10000));
	g_assert_true(wait_for(&t, "full", 10000));
	for (i = 0; i < BUSBAR_N_PAGES; i++)
		if (i != BUSBAR_PAGE_DEVICE)
			type(&t, "\t\f", busbar_page_get_title((BusbarPage)((i + 1) % BUSBAR_N_PAGES)));
	type(&t, "?", "Quit");
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
		if (!wait_for(&t, busbar_action_get_label((BusbarAction)i), 1000))
			g_error("no key for: %s", busbar_action_get_label((BusbarAction)i));
	quit(&t, " q");
}

static void
test_use(void)
{
	Terminal t = open_terminal("list", 40, 160);
	g_autofree gchar *path = g_build_filename(g_get_home_dir(), "out.md", NULL);
	g_autofree gchar *text = NULL;
	gint i;

	g_assert_true(wait_for(&t, "Fast", 10000));
	/* a filter, a device and its serial number, which is left out until
	 * asked for */
	type(&t, "/fast\r\f", "/fast");
	type(&t, "\r\f", "Connected");
	g_assert_null(strstr(t.seen->str, "SECRET"));
	type(&t, "i\f", "SECRET");
	type(&t, "i", NULL);
	/* names it */
	type(&t, "n\025Backup disk\r", "Renamed");
	type(&t, "\f", "Backup disk");
	type(&t, "n\025\r", "Renamed");
	/* what cannot be done says why */
	type(&t, "\033", NULL);
	type(&t, "\033", NULL);
	type(&t, "/nvme\r", NULL);
	type(&t, "e", "not a drive that can be ejected");
	/* writes the page into a file, asks before it does so again */
	type(&t, "xj\r\025~/out.md\r", "Written");
	type(&t, "xj\r\025~/out.md\r", "Replace");
	type(&t, "\033", NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	g_assert_nonnull(strstr(text, "NVMe"));
	/* a theme to look at, and back; then a setting */
	type(&t, "tjj", "Dark");
	type(&t, "\033", NULL);
	type(&t, "c", "history.days");
	type(&t, "jjjjj\r\02512\r", "12");
	type(&t, "\033", NULL);
	for (i = 0; i < 3; i++)
		type(&t, "s\f", "by");
	quit(&t, "q");
}

/* No size is too small, and none that it changes to. */
static void
test_sizes(void)
{
	static const gushort sizes[][2] = { { 1, 1 }, { 2, 5 }, { 5, 200 }, { 60, 10 }, { 24, 80 }, { 3, 3 }, { 50, 220 } };
	Terminal t = open_terminal("list", 24, 80);
	guint i;

	g_assert_true(wait_for(&t, "Fast", 10000));
	for (i = 0; i < G_N_ELEMENTS(sizes); i++)
	{
		struct winsize size;

		memset(&size, 0, sizeof size);
		size.ws_row = sizes[i][0];
		size.ws_col = sizes[i][1];
		g_assert_cmpint(ioctl(t.fd, TIOCSWINSZ, &size), ==, 0);
		(void)wait_for(&t, NULL, 100);
		type(&t, "?", NULL);
		(void)wait_for(&t, NULL, 60);
		type(&t, " cjGk\033tj\033/x\033\rjk\033\t", NULL);
		(void)wait_for(&t, NULL, 200);
		g_assert_cmpint(waitpid(t.pid, NULL, WNOHANG), ==, 0);
	}
	type(&t, "\f", "Devices");
	/* asked to end from outside, it puts the terminal back */
	g_assert_cmpint(kill(t.pid, SIGTERM), ==, 0);
	(void)wait_for(&t, "\033[?1049l", 3000);
	g_assert_nonnull(strstr(t.seen->str, "\033[?1049l"));
	quit(&t, NULL);
}

int
main(
	int    argc,
	char **argv
){
	gint result;

	g_test_init(&argc, &argv, NULL);
	root = fixture_build("desktop.tree");
	g_setenv("BUSBAR_ROOT", root, TRUE);
	g_test_add_func("/tui/parity", test_parity);
	g_test_add_func("/tui/use", test_use);
	g_test_add_func("/tui/sizes", test_sizes);
	result = g_test_run();
	fixture_remove(root);
	g_free(root);
	return result;
}
