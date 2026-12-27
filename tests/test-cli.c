/* test-cli.c - runs the real binary on a computer made of files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-fixture.h"

#include <signal.h>
#include <sys/wait.h>

#define PATIENCE "20"	/* seconds until a command counts as hung */

static gchar *root;

/* Runs busbar with @line's words and returns its exit status.  A command
 * that hangs gives 124. */
static gint
run(
	const gchar  *line,
	gchar       **out,
	gchar       **err
){
	g_autofree gchar *command = g_strdup_printf("timeout " PATIENCE " %s %s", BUSBAR_TEST_BINARY, line);
	g_autoptr(GError) error = NULL;
	gint status = 0;

	g_assert_true(g_spawn_command_line_sync(command, out, err, &status, &error));
	g_assert_no_error(error);
	g_assert_true(WIFEXITED(status));
	return WEXITSTATUS(status);
}

typedef struct
{
	const gchar *line;
	gint         status;
	const gchar *out;	/* in what it prints; NULL to not look */
	const gchar *err;
} Case;

static const Case cases[] =
{
	{ "", 0, "devices", NULL },
	{ "--help", 0, "Examples", NULL },
	{ "--version", 0, "busbar", NULL },
	{ "--license", 0, "Affero", NULL },
	{ "issues", 1, NULL, NULL },
	{ "issues nosuchthing", 0, NULL, NULL },
	{ "bus:usb", 0, "Fast", NULL },
	{ "tree", 0, "Fast", NULL },
	{ "list --sort=-size", 1, NULL, "no column" },
	{ "list --sort=name", 0, "Fast", NULL },
	{ "nonsense", 2, NULL, "no command" },
	{ "list -f pdf", 2, NULL, "no format" },
	{ "list --theme nosuch", 2, NULL, "no theme" },
	{ "-b web", 2, NULL, "no backend" },
	{ "device", 2, NULL, "which device" },
	{ "device nosuch", 1, NULL, "nosuch" },
	{ "list -o /nonexistent/x.txt", 1, NULL, "busbar:" },
	{ "config", 0, "history:", NULL },
	{ "config path", 0, "busbar/config.yaml", NULL },
	{ "config get general.theme", 0, "system", NULL },
	{ "config get no.such", 2, NULL, "no setting" },
	{ "config set history.days", 2, NULL, "usage" },
	{ "config set history.days 0", 1, NULL, "from 1" },
	{ "config set history.days 9", 0, "is now 9", NULL },
	{ "config get history.days", 0, "9", NULL },
	{ "name Fast", 2, NULL, "usage" },
	{ "name Fast Backup disk", 0, "Backup disk", NULL },
	{ "device 'Backup disk'", 0, "Backup disk", NULL },
	{ "place 'Backup disk' roof", 2, NULL, "back, front" },
	{ "place 'Backup disk' front", 0, "front", NULL },
	{ "name 'Backup disk' ''", 0, "own name", NULL },
	{ "device 'Backup disk'", 1, NULL, NULL },
	{ "search Fast", 0, "https://", NULL },
	{ "eject", 2, NULL, "usage" },
	{ "eject 'Test NVMe'", 1, NULL, "not a drive that can be ejected" },
	{ "themes", 0, "christmas-light", NULL },
	{ "fleet", 0, NULL, NULL },
	{ "report -f html", 0, "</html>", NULL }
};

static void
test_commands(void)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		g_autofree gchar *out = NULL;
		g_autofree gchar *err = NULL;
		gint status = run(cases[i].line, &out, &err);

		g_test_message("busbar %s: %d\n%s%s", cases[i].line, status, out, err);
		g_assert_cmpint(status, ==, cases[i].status);
		if (cases[i].out != NULL)
			g_assert_nonnull(strstr(out, cases[i].out));
		if (cases[i].err != NULL)
			g_assert_nonnull(strstr(err, cases[i].err));
	}
}

/* Every page answers in every format, and gives no serial number away. */
static void
test_pages(void)
{
	static const gchar * const formats[] = { "text", "md", "org", "html", "json", "yaml", "csv" };
	guint page;
	guint i;

	for (page = 0; page < BUSBAR_N_PAGES; page++)
		for (i = 0; i < G_N_ELEMENTS(formats); i++)
		{
			g_autofree gchar *line = g_strdup_printf("%s %s -f %s", busbar_page_get_name((BusbarPage)page),
			                                         page == BUSBAR_PAGE_DEVICE ? "Fast" : "", formats[i]);
			g_autofree gchar *out = NULL;
			g_autofree gchar *err = NULL;
			gint status = run(line, &out, &err);

			g_test_message("busbar %s: %d\n%s", line, status, err);
			g_assert_cmpint(status, ==, page == BUSBAR_PAGE_ISSUES ? 1 : 0);
			g_assert_cmpstr(out, !=, "");
			g_assert_cmpstr(err, ==, "");
			g_assert_null(strstr(out, "SECRET"));
		}
}

/* Every action of the library has a command; to scan is what each query
 * does. */
static void
test_actions(void)
{
	g_autofree gchar *help = NULL;
	guint i;

	g_assert_cmpint(run("--help", &help, NULL), ==, 0);
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
	{
		g_autofree gchar *command = g_strdup_printf("\n  %s ", busbar_action_get_name((BusbarAction)i));

		if (i != BUSBAR_ACTION_SCAN && strstr(help, command) == NULL)
			g_error("the command line lacks \"%s\"", busbar_action_get_name((BusbarAction)i));
	}
}

/* `watch` runs until it is told to stop, and then ends well. */
static void
test_watch(void)
{
	const gchar *argv[] = { BUSBAR_TEST_BINARY, "watch", NULL };
	g_autoptr(GError) error = NULL;
	gchar line[128];
	GPid pid;
	gint err = -1;
	gint status = 0;
	gssize n;

	g_assert_true(g_spawn_async_with_pipes(NULL, (gchar **)argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pid, NULL, NULL, &err, &error));
	g_assert_no_error(error);
	/* it says so once it watches */
	n = read(err, line, sizeof line - 1);
	g_assert_cmpint(n, >, 0);
	line[n] = '\0';
	g_assert_nonnull(strstr(line, "Watching"));
	g_assert_cmpint(kill(pid, SIGTERM), ==, 0);
	g_assert_cmpint(waitpid(pid, &status, 0), ==, pid);
	g_assert_true(WIFEXITED(status));
	g_assert_cmpint(WEXITSTATUS(status), ==, 0);
	close(err);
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
	g_test_add_func("/cli/commands", test_commands);
	g_test_add_func("/cli/pages", test_pages);
	g_test_add_func("/cli/actions", test_actions);
	g_test_add_func("/cli/watch", test_watch);
	result = g_test_run();
	fixture_remove(root);
	g_free(root);
	return result;
}
