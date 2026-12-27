/* test-gtk.c - runs the GTK client on a display of its own and uses it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The display is GTK's broadway server, on a socket in the test's private
 * runtime folder: the session one works in is never touched.  Without that
 * server the test is skipped.
 */

#include "busbar-fixture.h"
#include "busbar-client.h"

#include <adwaita.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>

#if defined(__SANITIZE_ADDRESS__)
/* GTK, Pango and fontconfig keep caches until the end, which is no leak of
 * ours.  The other tests look for leaks in everything but this client. */
const char *
__asan_default_options(void);

const char *
__asan_default_options(void)
{
	return "detect_leaks=0";
}
#endif

#define STEP_MS  50
#define PATIENCE 200	/* steps until a wait has failed: 10 s */

typedef struct
{
	BusbarApp *app;
	guint      step;
	guint      waited;
} Drive;

/* Whether @text is on a label somewhere under @widget. */
static gboolean
has_label(
	GtkWidget   *widget,
	const gchar *text
){
	GtkWidget *child;

	if (GTK_IS_LABEL(widget) && strstr(gtk_label_get_text(GTK_LABEL(widget)), text) != NULL)
		return TRUE;
	for (child = gtk_widget_get_first_child(widget); child != NULL; child = gtk_widget_get_next_sibling(child))
		if (gtk_widget_get_visible(child) && has_label(child, text))
			return TRUE;
	return FALSE;
}

static AdwWindow *
get_window(void)
{
	g_autoptr(GListModel) windows = gtk_window_get_toplevels();
	guint i;

	g_object_ref(windows);
	for (i = 0; i < g_list_model_get_n_items(windows); i++)
	{
		g_autoptr(GObject) window = (GObject *)g_list_model_get_item(windows, i);

		if (ADW_IS_WINDOW(window))
			return ADW_WINDOW(window);
	}
	return NULL;
}

static void
act(
	const gchar *name
){
	g_assert_true(gtk_widget_activate_action(GTK_WIDGET(get_window()), name, NULL));
}

/* What each step waits to see, after what it does. */
static gboolean
on_step(
	gpointer user_data
){
	Drive *drive = (Drive *)user_data;
	AdwWindow *window = get_window();
	AdwDialog *dialog = window != NULL ? adw_window_get_visible_dialog(window) : NULL;
	const guint pages = BUSBAR_N_PAGES;
	guint step = drive->step;
	gboolean seen = FALSE;
	GtkWidget *focus;
	guint i;

	if (window == NULL)
		return G_SOURCE_CONTINUE;
	/* with the focus in something hidden no key would work */
	focus = gtk_window_get_focus(GTK_WINDOW(window));
	if (step > 0 && focus != NULL)
		g_assert_true(gtk_widget_get_mapped(focus));
	if (step == 0)
		/* it opened on the filter it was given */
		seen = has_label(GTK_WIDGET(window), "Fast <b>Disk</b>");
	else if (step <= pages)
	{
		BusbarPage page = (BusbarPage)(step - 1);

		if (drive->waited == 0)
			g_assert_true(gtk_widget_activate_action(GTK_WIDGET(window), "win.page", "s", busbar_page_get_name(page)));
		seen = has_label(GTK_WIDGET(window), busbar_page_get_title(page == BUSBAR_PAGE_DEVICE ? BUSBAR_PAGE_DEVICES : page));
	}
	else
		switch (step - pages)
		{
		case 1:
			/* every action of the library has a key here */
			if (drive->waited == 0)
				act("win.help");
			seen = dialog != NULL;
			for (i = 0; seen && i < BUSBAR_N_ACTIONS; i++)
				seen = has_label(GTK_WIDGET(dialog), busbar_action_get_label((BusbarAction)i));
			break;
		case 2:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL;
			break;
		case 3:
			if (drive->waited == 0)
			{
				act("win.cards");
				g_assert_true(gtk_widget_activate_action(GTK_WIDGET(window), "win.page", "s", "devices"));
			}
			seen = has_label(GTK_WIDGET(window), "Fast <b>Disk</b>");
			break;
		case 4:
			if (drive->waited == 0)
				act("win.palette");
			seen = dialog != NULL && has_label(GTK_WIDGET(dialog), "Fast <b>Disk</b>");
			break;
		case 5:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL;
			break;
		case 6:
			/* the device that the command line named is beside the page, and
			 * its serial number is not */
			g_assert_false(has_label(GTK_WIDGET(window), "SECRET"));
			if (drive->waited == 0)
				act("win.ids");
			seen = has_label(GTK_WIDGET(window), "SECRET");
			break;
		case 7:
			if (drive->waited == 0)
				act("win.name");
			seen = dialog != NULL && has_label(GTK_WIDGET(dialog), "Rename");
			break;
		case 8:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL;
			break;
		case 9:
			if (drive->waited == 0)
				act("win.place");
			seen = dialog != NULL && has_label(GTK_WIDGET(dialog), "Where is this port?");
			break;
		case 10:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL;
			break;
		case 11:
			if (drive->waited == 0)
				act("win.report");
			seen = dialog != NULL && has_label(GTK_WIDGET(dialog), "Every page");
			break;
		case 12:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL;
			break;
		case 13:
			/* one row for each setting, and a swatch for each theme */
			if (drive->waited == 0)
				act("win.config");
			seen = dialog != NULL && has_label(GTK_WIDGET(dialog), "history.days");
			break;
		case 14:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL;
			break;
		case 15:
			if (drive->waited == 0)
				act("win.themes");
			seen = dialog != NULL && has_label(GTK_WIDGET(dialog), "Christmas Light");
			break;
		case 16:
			if (dialog != NULL && drive->waited == 0)
				adw_dialog_force_close(dialog);
			seen = dialog == NULL && busbar_app_set_theme(drive->app, "christmas-light", NULL);
			break;
		case 17:
			if (drive->waited == 0)
				act("win.scan");
			seen = has_label(GTK_WIDGET(window), "Scanned");
			break;
		default:
			act("win.quit");
			return G_SOURCE_REMOVE;
		}
	if (!seen && ++drive->waited > PATIENCE)
		g_error("step %u never came", step);
	if (seen)
	{
		drive->step++;
		drive->waited = 0;
	}
	return G_SOURCE_CONTINUE;
}

static void
on_loaded(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_assert_true(busbar_app_load_finish(BUSBAR_APP(source), result, NULL));
	*(gboolean *)user_data = TRUE;
}

/* In the server's process: it ends with the test, even one that fails. */
static void
end_with_test(
	gpointer unused
){
	(void)unused;
	(void)prctl(PR_SET_PDEATHSIG, SIGTERM);
}

static void
test_client(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autofree gchar *server = g_find_program_in_path("gtk4-broadwayd");
	g_autofree gchar *socket = g_build_filename(g_get_user_runtime_dir(), "http.sock", NULL);
	g_autofree gchar *display = g_build_filename(g_get_user_runtime_dir(), "broadway8.socket", NULL);
	const gchar *argv[] = { NULL, "-u", NULL, ":7", NULL };
	gchar *words[] = { "device", "Fast", NULL };
	ClientOptions options;
	Drive drive;
	gboolean loaded = FALSE;
	GPid pid = 0;
	guint i;

	if (server == NULL)
	{
		g_test_skip("gtk4-broadwayd is not installed");
		fixture_remove(root);
		return;
	}
	argv[0] = server;
	argv[2] = socket;
	g_assert_true(g_spawn_async(NULL, (gchar **)argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
	                            end_with_test, NULL, &pid, NULL));
	for (i = 0; i < 100 && !g_file_test(display, G_FILE_TEST_EXISTS); i++)
		g_usleep(50000);
	g_setenv("GDK_BACKEND", "broadway", TRUE);
	g_setenv("BROADWAY_DISPLAY", ":7", TRUE);

	memset(&options, 0, sizeof options);
	memset(&drive, 0, sizeof drive);
	options.words = words;
	drive.app = busbar_app_new(root);
	busbar_app_load_async(drive.app, NULL, on_loaded, &loaded);
	while (!loaded)
		g_main_context_iteration(NULL, TRUE);
	g_timeout_add(STEP_MS, on_step, &drive);
	g_assert_cmpint(busbar_gtk_run(drive.app, &options), ==, EXIT_DONE);
	g_assert_cmpuint(drive.step, >, BUSBAR_N_PAGES);
	g_object_unref(drive.app);
	g_assert_cmpint(kill(pid, SIGTERM), ==, 0);
	g_assert_cmpint(waitpid(pid, NULL, 0), ==, pid);
	fixture_remove(root);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/gtk/client", test_client);
	return g_test_run();
}
