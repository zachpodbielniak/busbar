/* test-app.c - settings, names, the log, the fleet, and what ejecting asks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-fixture.h"
#include "action/busbar-eject-private.h"
#include "fleet/busbar-fleet-private.h"
#include "history/busbar-history-private.h"
#include "probe/busbar-monitor-private.h"

typedef gboolean (*FinishFunc)(BusbarApp *app, GAsyncResult *result, GError **error);

typedef struct
{
	FinishFunc  finish;
	gboolean    done;
	gboolean    worked;
	GError     *error;
} Wait;

static void
on_done(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Wait *wait = (Wait *)user_data;

	wait->worked = wait->finish(BUSBAR_APP(source), result, &wait->error);
	wait->done = TRUE;
}

static void
wait_for(
	Wait *wait
){
	while (!wait->done)
		g_main_context_iteration(NULL, TRUE);
	g_assert_no_error(wait->error);
	g_assert_true(wait->worked);
}

static void
refresh(
	BusbarApp *app
){
	Wait wait = { busbar_app_refresh_finish, FALSE, FALSE, NULL };

	busbar_app_refresh_async(app, NULL, on_done, &wait);
	wait_for(&wait);
}

static BusbarApp *
open_app(
	const gchar *root
){
	BusbarApp *app = busbar_app_new(root);
	Wait wait = { busbar_app_load_finish, FALSE, FALSE, NULL };

	busbar_app_load_async(app, NULL, on_done, &wait);
	wait_for(&wait);
	return app;
}

static void
configure(
	BusbarApp   *app,
	const gchar *name,
	const gchar *value
){
	Wait wait = { busbar_app_configure_finish, FALSE, FALSE, NULL };

	busbar_app_configure_async(app, name, value, NULL, on_done, &wait);
	wait_for(&wait);
}

static gchar *
read_file(
	const gchar *base,
	const gchar *name
){
	g_autofree gchar *path = g_build_filename(base, "busbar", name, NULL);
	gchar *text = NULL;

	g_file_get_contents(path, &text, NULL, NULL);
	return text;
}

/* ── settings ────────────────────────────────────────────────────────── */

static void
test_config(void)
{
	g_autoptr(BusbarConfig) config = busbar_config_new();
	g_autoptr(BusbarApp) app = NULL;
	g_autoptr(BusbarApp) again = NULL;
	g_autofree gchar *folder = g_build_filename(g_get_user_config_dir(), "busbar", NULL);
	g_autofree gchar *path = g_build_filename(folder, "config.yaml", NULL);
	g_autofree gchar *text = NULL;
	GError *error = NULL;

	g_assert_true(busbar_config_get_bool(config, "history.enabled"));
	g_assert_true(busbar_config_set(config, "history.enabled", "no", NULL));
	g_assert_false(busbar_config_get_bool(config, "history.enabled"));
	g_assert_false(busbar_config_set(config, "history.days", "0", &error));
	g_assert_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID);
	g_clear_error(&error);
	g_assert_false(busbar_config_set(config, "general.backend", "web", &error));
	g_clear_error(&error);
	g_assert_false(busbar_config_set(config, "no.such", "1", &error));
	g_assert_error(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a file with a note, a mistake and a key of somebody else's */
	g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, "# my note\ngeneral:\n  theme: nord\nhistory:\n  days: 12\nother:\n  thing: 1\n", -1, NULL));
	app = open_app("/nonexistent");
	g_assert_cmpstr(busbar_theme_get_name(busbar_app_get_theme(app)), ==, "nord");
	g_assert_cmpint(busbar_config_get_int(busbar_app_get_config(app), "history.days"), ==, 12);
	configure(app, "general.theme", "dracula");
	configure(app, "notify.dropouts", "false");
	text = read_file(g_get_user_config_dir(), "config.yaml");
	g_assert_nonnull(strstr(text, "# my note"));
	g_assert_nonnull(strstr(text, "thing: 1"));
	again = open_app("/nonexistent");
	g_assert_cmpstr(busbar_theme_get_name(busbar_app_get_theme(again)), ==, "dracula");
	g_assert_false(busbar_config_get_bool(busbar_app_get_config(again), "notify.dropouts"));
	g_assert_cmpint(g_remove(path), ==, 0);
}

/* What `config` prints is a file busbar reads. */
static void
test_config_yaml(void)
{
	g_autoptr(BusbarConfig) config = busbar_config_new();
	g_autoptr(BusbarApp) app = NULL;
	g_autofree gchar *folder = g_build_filename(g_get_user_config_dir(), "busbar", NULL);
	g_autofree gchar *path = g_build_filename(folder, "config.yaml", NULL);
	g_autofree gchar *text = NULL;
	const BusbarConfigKey *keys;
	guint n;
	guint i;

	g_assert_true(busbar_config_set(config, "fleet.folder", "/a \"b\" #c", NULL));
	text = busbar_config_to_yaml(config);
	g_assert_cmpint(g_mkdir_with_parents(folder, 0700), ==, 0);
	g_assert_true(g_file_set_contents(path, text, -1, NULL));
	app = open_app("/nonexistent");
	keys = busbar_config_get_keys(&n);
	for (i = 0; i < n; i++)
		g_assert_cmpstr(busbar_config_get_text(busbar_app_get_config(app), keys[i].name), ==, busbar_config_get_text(config, keys[i].name));
	g_assert_cmpint(g_remove(path), ==, 0);
}

/* ── names ───────────────────────────────────────────────────────────── */

static const BusbarDevice *
find(
	BusbarApp   *app,
	const gchar *name
){
	return busbar_snapshot_find_device(busbar_app_get_state(app)->snapshot, name, NULL);
}

static void
test_names(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autoptr(BusbarApp) app = open_app(root);
	g_autoptr(BusbarApp) again = NULL;
	g_autofree gchar *saved = NULL;
	Wait wait = { busbar_app_rename_finish, FALSE, FALSE, NULL };

	refresh(app);
	busbar_app_rename_async(app, "Fast", "Backup disk", NULL, on_done, &wait);
	wait_for(&wait);
	g_assert_nonnull(find(app, "Backup disk"));
	/* its own name is still known, and the file gives no serial away */
	g_assert_nonnull(strstr(find(app, "Backup disk")->model, "Fast"));
	saved = read_file(g_get_user_config_dir(), "names.yaml");
	g_assert_nonnull(strstr(saved, "Backup disk"));
	g_assert_null(strstr(saved, "SECRET"));

	wait.done = FALSE;
	wait.finish = busbar_app_place_finish;
	busbar_app_place_async(app, "Backup disk", BUSBAR_PLACEMENT_FRONT, NULL, on_done, &wait);
	wait_for(&wait);
	again = open_app(root);
	refresh(again);
	g_assert_cmpint(find(again, "Backup disk")->placement, ==, BUSBAR_PLACEMENT_FRONT);
	g_assert_cmpint(busbar_snapshot_get_port(busbar_app_get_state(again)->snapshot, "usb:usb2:1")->placement, ==, BUSBAR_PLACEMENT_FRONT);

	wait.done = FALSE;
	wait.finish = busbar_app_rename_finish;
	busbar_app_rename_async(app, "Backup disk", "", NULL, on_done, &wait);
	wait_for(&wait);
	g_assert_null(find(app, "Backup disk"));
	fixture_remove(root);
}

/* ── the log ─────────────────────────────────────────────────────────── */

static guint
count_events(
	BusbarApp       *app,
	BusbarEventKind  kind
){
	GPtrArray *events = busbar_app_get_state(app)->events;
	guint count = 0;
	guint i;

	for (i = 0; i < events->len; i++)
		count += ((const BusbarEvent *)g_ptr_array_index(events, i))->kind == kind;
	return count;
}

static void
on_event(
	BusbarApp         *app,
	const BusbarEvent *event,
	gpointer           user_data
){
	(void)app;
	g_assert_nonnull(event->name);
	(*(guint *)user_data)++;
}

static void
test_watch(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autofree gchar *here = g_build_filename(root, "sys/devices/pci0000:00/0000:00:14.0/usb1/1-1", NULL);
	g_autofree gchar *away = g_build_filename(root, "away", NULL);
	g_autofree gchar *log = NULL;
	g_autoptr(BusbarApp) recorder = open_app(root);
	g_autoptr(BusbarApp) other = open_app(root);
	g_autoptr(GPtrArray) marker = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	guint heard = 0;

	g_signal_connect(recorder, "event", G_CALLBACK(on_event), &heard);
	busbar_app_start_watching(recorder);
	refresh(recorder);
	g_assert_true(busbar_app_is_recording(recorder));
	/* only one records */
	busbar_app_start_watching(other);
	refresh(other);
	g_assert_false(busbar_app_is_recording(other));
	g_assert_cmpuint(busbar_app_get_state(recorder)->events->len, ==, 0);

	/* the drive goes, and is back in a moment: a dropout */
	g_assert_cmpint(g_rename(here, away), ==, 0);
	refresh(recorder);
	g_assert_cmpuint(count_events(recorder, BUSBAR_EVENT_DISCONNECTED), ==, 1);
	g_assert_cmpint(g_rename(away, here), ==, 0);
	refresh(recorder);
	g_assert_cmpuint(count_events(recorder, BUSBAR_EVENT_CONNECTED), ==, 1);
	g_assert_cmpuint(count_events(recorder, BUSBAR_EVENT_DROPOUT), ==, 1);
	g_assert_cmpuint(heard, ==, 3);
	g_assert_cmpint(((const BusbarIssue *)g_ptr_array_index(busbar_app_get_state(recorder)->issues, 0))->kind, ==, BUSBAR_ISSUE_DROPOUT);

	/* the other one saw the same and wrote nothing, but reads it */
	refresh(other);
	g_assert_cmpuint(busbar_app_get_state(other)->events->len, ==, 3);

	/* ejected first: no dropout */
	{
		g_autofree gchar *folder = g_build_filename(g_get_user_state_dir(), "busbar", NULL);
		g_autofree gchar *path = g_build_filename(folder, "events.jsonl", NULL);
		BusbarEvent *event = busbar_event_new(g_get_real_time() / G_USEC_PER_SEC, BUSBAR_EVENT_EJECTED, find(recorder, "Fast")->handle, "Disk", NULL, NULL);
		g_autofree gchar *line = busbar_event_to_json(event);
		FILE *file = fopen(path, "a");

		g_ptr_array_add(marker, event);
		g_assert_nonnull(file);
		/* a torn line costs nothing but itself */
		fprintf(file, "{\"at\":12,\"ki\n%s\n", line);
		fclose(file);
	}
	refresh(recorder);
	g_assert_cmpint(g_rename(here, away), ==, 0);
	refresh(recorder);
	g_assert_cmpint(g_rename(away, here), ==, 0);
	refresh(recorder);
	g_assert_cmpuint(count_events(recorder, BUSBAR_EVENT_DROPOUT), ==, 1);
	g_assert_cmpuint(count_events(recorder, BUSBAR_EVENT_CONNECTED), ==, 2);
	log = read_file(g_get_user_state_dir(), "events.jsonl");
	g_assert_null(strstr(log, "SECRET"));

	/* the recorder leaves, and the other takes over */
	busbar_app_stop_watching(recorder);
	refresh(other);
	g_assert_true(busbar_app_is_recording(other));
	busbar_app_stop_watching(other);
	fixture_remove(root);
}

static void
test_diff(void)
{
	g_autoptr(BusbarSnapshot) before = busbar_snapshot_new();
	g_autoptr(BusbarSnapshot) after = busbar_snapshot_new();
	g_autoptr(GPtrArray) log = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	g_autoptr(GPtrArray) asleep = NULL;
	g_autoptr(GPtrArray) late = NULL;
	BusbarDevice *drive = busbar_device_new("usb:1-1", "Drive", BUSBAR_KIND_STORAGE, BUSBAR_BUS_USB);

	g_ptr_array_add(after->devices, drive);
	g_ptr_array_add(log, busbar_event_new(1000, BUSBAR_EVENT_DISCONNECTED, drive->handle, "Drive", NULL, NULL));
	/* a computer that slept, and a drive that took its time */
	asleep = busbar_history_diff(before, after, log, 1005, 60, TRUE);
	g_assert_cmpuint(asleep->len, ==, 1);
	late = busbar_history_diff(before, after, log, 1061, 60, FALSE);
	g_assert_cmpuint(late->len, ==, 1);
}

/* ── the fleet ───────────────────────────────────────────────────────── */

static void
test_fleet(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autofree gchar *folder = g_dir_make_tmp("busbar-fleet.XXXXXX", NULL);
	g_autofree gchar *bad = g_build_filename(folder, "broken.json", NULL);
	g_autofree gchar *other = g_build_filename(folder, "other.json", NULL);
	g_autofree gchar *mine = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *name = busbar_fleet_file_name("../../etc/x");
	g_autoptr(BusbarApp) app = open_app(root);
	g_autoptr(BusbarDocument) page = NULL;
	Wait wait = { busbar_app_sync_fleet_finish, FALSE, FALSE, NULL };
	const BusbarBlock *table;

	g_assert_null(strchr(name, '/'));
	g_assert_cmpint(name[0], !=, '.');
	g_assert_true(g_file_set_contents(bad, "{\"schema\":1,\"issues\":7,\"issue_counts\":[],\"taken_at\":\"x\",\"devices\":-5}", -1, NULL));
	g_assert_true(g_file_set_contents(other, "{\"schema\":1,\"issue_counts\":{\"bad\":2},\"issues\":[{\"title\":\"Disk\\u001b[31m fails\"}]}", -1, NULL));
	refresh(app);
	configure(app, "fleet.folder", folder);
	configure(app, "fleet.name", "me");
	busbar_app_sync_fleet_async(app, NULL, on_done, &wait);
	wait_for(&wait);
	g_assert_cmpuint(busbar_app_get_state(app)->fleet->len, ==, 3);
	page = busbar_page_build(BUSBAR_PAGE_FLEET, busbar_app_get_state(app), NULL, NULL);
	table = (const BusbarBlock *)g_ptr_array_index(page->blocks, 0);
	/* the worst first, and nothing that a terminal would obey */
	g_assert_cmpstr(((const BusbarCell *)g_ptr_array_index(((const BusbarRow *)g_ptr_array_index(table->rows, 0))->cells, 0))->text, ==, "other");
	g_assert_cmpstr(((const BusbarCell *)g_ptr_array_index(((const BusbarRow *)g_ptr_array_index(table->rows, 0))->cells, 5))->text, ==, "Disk[31m fails");
	mine = g_build_filename(folder, "me.json", NULL);
	g_assert_true(g_file_get_contents(mine, &text, NULL, NULL));
	g_assert_null(strstr(text, "SECRET"));
	configure(app, "fleet.folder", "");
	fixture_remove(folder);
	fixture_remove(root);
}

/* ── ejecting, on invented answers of UDisks2 ────────────────────────── */

#define BLOCK(path, device, drive, more) \
	"objectpath '/b/" path "': {'org.freedesktop.UDisks2.Block': {'Device': <b'/dev/" device "'>, 'Drive': <objectpath '" drive "'>}" more "}"
#define MOUNTED(where) ", 'org.freedesktop.UDisks2.Filesystem': {'MountPoints': <[b'" where "']>}"
#define DRIVE(path, off, eject) \
	"objectpath '" path "': {'org.freedesktop.UDisks2.Drive': {'CanPowerOff': <" off ">, 'Ejectable': <" eject ">}}"

static gchar *
plan(
	const gchar  *objects,
	const gchar  *block,
	GError      **error
){
	g_autoptr(GVariant) all = g_variant_parse(G_VARIANT_TYPE("a{oa{sa{sv}}}"), objects, NULL, NULL, error);
	g_autoptr(GPtrArray) steps = NULL;
	GString *text;
	guint i;

	g_assert_nonnull(all);
	steps = busbar_eject_plan(all, block, error);
	if (steps == NULL)
		return NULL;
	text = g_string_new(NULL);
	for (i = 0; i < steps->len; i++)
	{
		const BusbarEjectStep *step = (const BusbarEjectStep *)g_ptr_array_index(steps, i);

		g_assert_cmpint(step->is_last, ==, i + 1 == steps->len);
		g_string_append_printf(text, "%s%s %s", i > 0 ? ", " : "", step->method, step->path);
	}
	return g_string_free_and_steal(text);
}

static void
test_eject(void)
{
	g_autofree gchar *usual = NULL;
	g_autofree gchar *locked = NULL;
	g_autofree gchar *card = NULL;
	GError *error = NULL;

	usual = plan("{" BLOCK("sda", "sda", "/", "") ", " BLOCK("sdb", "sdb", "/d/u", "") ", " BLOCK("sdb1", "sdb1", "/d/u", MOUNTED("/run/media/me/x")) ", "
	             DRIVE("/d/u", "true", "true") "}", "sdb", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(usual, ==, "Unmount /b/sdb1, PowerOff /d/u");

	locked = plan("{" BLOCK("sdb", "sdb", "/d/u", ", 'org.freedesktop.UDisks2.Encrypted': {'CleartextDevice': <objectpath '/b/dm'>}") ", "
	              BLOCK("dm", "dm-0", "/", MOUNTED("/run/media/me/x")) ", " DRIVE("/d/u", "true", "false") "}", "sdb", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(locked, ==, "Unmount /b/dm, Lock /b/sdb, PowerOff /d/u");

	card = plan("{" BLOCK("mmc", "mmcblk0", "/d/c", MOUNTED("/run/media/me/c")) ", " DRIVE("/d/c", "false", "true") "}", "mmcblk0", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(card, ==, "Unmount /b/mmc, Eject /d/c");

	/* the drive the computer runs from is never touched */
	g_assert_null(plan("{" BLOCK("sdb", "sdb", "/d/u", "") ", " BLOCK("sdb2", "sdb2", "/d/u", MOUNTED("/var")) ", " DRIVE("/d/u", "true", "true") "}",
	                   "sdb", &error));
	g_assert_error(error, BUSBAR_ERROR, BUSBAR_ERROR_REFUSED);
	g_clear_error(&error);
	g_assert_null(plan("{" DRIVE("/d/u", "true", "true") "}", "sdz", &error));
	g_assert_error(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND);
	g_clear_error(&error);
}

/* A drive that is no drive to eject is refused before anything is asked. */
static void
test_eject_refused(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autoptr(BusbarApp) app = open_app(root);
	Wait wait = { busbar_app_eject_finish, FALSE, FALSE, NULL };

	refresh(app);
	busbar_app_eject_async(app, "Test NVMe", NULL, on_done, &wait);
	while (!wait.done)
		g_main_context_iteration(NULL, TRUE);
	g_assert_error(wait.error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_SUPPORTED);
	g_clear_error(&wait.error);
	fixture_remove(root);
}

static void
test_search(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autoptr(BusbarApp) app = open_app(root);
	g_autofree gchar *uri = NULL;

	refresh(app);
	uri = busbar_app_get_search_uri(app, "Fast", NULL);
	g_assert_cmpstr(uri, ==, "https://duckduckgo.com/?q=Samsung%20Fast%20%3Cb%3EDisk%3C%2Fb%3E");
	fixture_remove(root);
}

static void
test_monitor(void)
{
	static const gchar usb[] = "libudev\0xxxx\0ACTION=add\0SUBSYSTEM=usb\0";
	static const gchar power[] = "change@/x\0SUBSYSTEM=power_supply\0";
	static const gchar other[] = "change@/x\0SUBSYSTEM=backlight\0";

	g_assert_cmpuint(busbar_monitor_judge(usb, sizeof usb - 1), ==, 300);
	g_assert_cmpuint(busbar_monitor_judge(power, sizeof power - 1), ==, 5000);
	g_assert_cmpuint(busbar_monitor_judge(other, sizeof other - 1), ==, 0);
	g_assert_cmpuint(busbar_monitor_judge("", 0), ==, 0);
}

/* ── nothing blocks the main thread ──────────────────────────────────── */

#define BEAT_MS   10
#define LATE_MS   400	/* a loaded test machine is late too, but not like this */

typedef struct
{
	gint64 last;
	gint64 worst;	/* the longest the main loop did not turn, in us */
	guint  beats;
} Heart;

static gboolean
on_beat(
	gpointer user_data
){
	Heart *heart = (Heart *)user_data;
	gint64 now = g_get_monotonic_time();

	heart->worst = MAX(heart->worst, now - heart->last);
	heart->last = now;
	heart->beats++;
	return G_SOURCE_CONTINUE;
}

static GMutex sick_lock;
static GCond sick_cond;
static gboolean sick;

gchar *
__real_busbar_io_read(const gchar *path, gsize max_bytes, gsize *length, GError **error);

gchar *
__wrap_busbar_io_read(const gchar *path, gsize max_bytes, gsize *length, GError **error);

/* The linker puts this in the place of busbar_io_read() (rules.mk).  While
 * @sick is set, a USB device never answers, as a wedged one does not. */
gchar *
__wrap_busbar_io_read(
	const gchar  *path,
	gsize         max_bytes,
	gsize        *length,
	GError      **error
){
	g_mutex_lock(&sick_lock);
	while (sick && strstr(path, "/bus/usb/") != NULL)
		g_cond_wait(&sick_cond, &sick_lock);
	g_mutex_unlock(&sick_lock);
	return __real_busbar_io_read(path, max_bytes, length, error);
}

static void
set_sick(
	gboolean value
){
	g_mutex_lock(&sick_lock);
	sick = value;
	g_cond_broadcast(&sick_cond);
	g_mutex_unlock(&sick_lock);
}

/* One source never answers.  The main loop must turn all the while, and
 * everything else must still be found. */
static void
test_responsive(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autoptr(BusbarApp) app = NULL;
	BusbarState *state;
	Heart heart = { 0, 0, 0 };
	guint source;
	guint i;

	heart.last = g_get_monotonic_time();
	source = g_timeout_add(BEAT_MS, on_beat, &heart);
	app = open_app(root);
	set_sick(TRUE);
	refresh(app);
	state = busbar_app_get_state(app);
	g_assert_cmpuint(state->snapshot->notes->len, >, 0);
	g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(state->snapshot->notes, 0), "did not answer"));
	g_assert_nonnull(busbar_snapshot_find_device(state->snapshot, "Test NVMe", NULL));
	/* what the clients do on the main thread is short as well */
	for (i = 0; i < BUSBAR_N_PAGES; i++)
	{
		BusbarPageOptions options = { NULL, "Test NVMe", FALSE, FALSE, NULL };
		BusbarRenderOptions render = { BUSBAR_FORMAT_HTML, 0, FALSE, NULL };
		g_autofree gchar *text = busbar_page_render((BusbarPage)i, state, &options, &render, NULL);

		g_assert_nonnull(text);
		g_main_context_iteration(NULL, TRUE);
	}
	g_source_remove(source);
	g_test_message("%u beats, the longest gap %d ms", heart.beats, (gint)(heart.worst / 1000));
	g_assert_cmpuint(heart.beats, >, 100);
	g_assert_cmpint(heart.worst, <, LATE_MS * 1000);
	/* and once it answers again, so does busbar */
	set_sick(FALSE);
	g_usleep(300000);
	refresh(app);
	g_assert_nonnull(busbar_snapshot_find_device(busbar_app_get_state(app)->snapshot, "Fast", NULL));
	fixture_remove(root);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/app/config", test_config);
	g_test_add_func("/app/config-yaml", test_config_yaml);
	g_test_add_func("/app/names", test_names);
	g_test_add_func("/app/diff", test_diff);
	g_test_add_func("/app/watch", test_watch);
	g_test_add_func("/app/fleet", test_fleet);
	g_test_add_func("/app/eject", test_eject);
	g_test_add_func("/app/eject-refused", test_eject_refused);
	g_test_add_func("/app/search", test_search);
	g_test_add_func("/app/monitor", test_monitor);
	g_test_add_func("/app/responsive", test_responsive);
	return g_test_run();
}
