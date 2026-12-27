/* busbar-app.c - everything together: what a client talks to
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Holds the settings, the names, the log and the newest state, and keeps
 * them current.  It lives on one main context and does all of its waiting
 * on workers.
 *
 * A refresh is: scan, compare with the last scan, write down what
 * happened, read the log back, build a new state.  Refreshes asked for
 * while one runs share the next one, so a burst of changes costs two scans
 * and not twenty.
 *
 * The fleet's folder may be a network share that hangs.  It is read on its
 * own, and nothing waits for it unless asked to.
 */

#include "busbar.h"
#include "action/busbar-eject-private.h"
#include "config/busbar-config-private.h"
#include "document/busbar-text-private.h"
#include "fleet/busbar-fleet-private.h"
#include "history/busbar-history-private.h"
#include "probe/busbar-monitor-private.h"
#include "util/busbar-io-private.h"

#include <string.h>
#include <time.h>
#include <unistd.h>

#define FILE_TIMEOUT  5000
#define WAKE_SECONDS  30	/* devices come back for this long after a sleep */
#define FOLLOW_MS     2000	/* when to look for what the recorder wrote */
#define MAX_NOTICES   3		/* a dock is twenty devices, not twenty notices */

struct _BusbarApp
{
	GObject        parent_instance;

	gchar         *root;
	gchar         *config_path;
	gchar         *names_path;
	gchar         *state_dir;
	BusbarProbe   *probe;
	BusbarConfig  *config;
	GHashTable    *names;		/* identity -> the user's name */
	GHashTable    *places;		/* port or device identity -> place */
	GListModel    *themes;
	BusbarTheme   *theme;

	BusbarState   *state;
	GPtrArray     *fleet;
	GPtrArray     *running;		/* GTask: the refresh that runs */
	GPtrArray     *waiting;		/* GTask: the one after it */
	BusbarSnapshot *scanned;	/* between a scan and its state */
	GPtrArray     *fresh;		/* what happened, meanwhile */

	gboolean       watching;
	BusbarMonitor *monitor;
	GMainContext  *context;		/* where this was made, and lives */
	GSource       *periodic;
	GSource       *follow;
	gint           lock;		/* held while this is the recorder */
	gboolean       comparing;	/* the last scan was already recorded from */
	gint64         slept;		/* seconds the computer has slept, in all */
	gint64         woke_at;
	gboolean       syncing;
};

enum { PROP_0, PROP_ROOT, PROP_BUSY, PROP_THEME, N_PROPS };
enum { CHANGED, EVENT, N_SIGNALS };

static GParamSpec *props[N_PROPS];
static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(BusbarApp, busbar_app, G_TYPE_OBJECT)

static void start_refresh(BusbarApp *self);

/* A timer on this app's own context, which need not be the default one. */
static GSource *
add_timer(
	BusbarApp   *self,
	guint        milliseconds,
	GSourceFunc  callback
){
	GSource *timer = g_timeout_source_new(milliseconds);

	g_source_set_callback(timer, callback, self, NULL);
	g_source_attach(timer, self->context);
	return timer;
}

static void
stop_timer(
	GSource **timer
){
	if (*timer != NULL)
		g_source_destroy(*timer);
	g_clear_pointer(timer, g_source_unref);
}

/* ── loading ─────────────────────────────────────────────────────────── */

typedef struct
{
	gchar        *config_path;
	gchar        *names_path;
	BusbarConfig *config;
	GHashTable   *names;
	GHashTable   *places;
} Loaded;

static void
loaded_free(
	gpointer data
){
	Loaded *loaded = (Loaded *)data;

	g_free(loaded->config_path);
	g_free(loaded->names_path);
	g_clear_object(&loaded->config);
	g_clear_pointer(&loaded->names, g_hash_table_unref);
	g_clear_pointer(&loaded->places, g_hash_table_unref);
	g_free(loaded);
}

/* On a worker.  A file that cannot be read is an error to see, not one to
 * stop at: the defaults still work. */
static gpointer
load_files(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const Loaded *paths = (const Loaded *)data;
	Loaded *loaded = g_new0(Loaded, 1);
	g_autoptr(GError) problem = NULL;

	(void)cancellable;
	(void)error;
	loaded->config = busbar_config_new();
	if (!busbar_config_load_file(loaded->config, paths->config_path, &problem))
		g_message("The settings are left at their defaults. %s", problem->message);
	g_clear_error(&problem);
	loaded->names = busbar_yaml_read_section(paths->names_path, "names", &problem);
	if (loaded->names == NULL)
		g_message("Your names are not used. %s", problem->message);
	else
		loaded->places = busbar_yaml_read_section(paths->names_path, "places", NULL);
	return loaded;
}

static void
on_themes(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	BusbarApp *self = BUSBAR_APP(g_task_get_source_object(task));
	g_autoptr(GListModel) themes = busbar_theme_list_finish(result, NULL);
	g_autoptr(GError) error = NULL;

	(void)source;
	if (themes != NULL)
		g_set_object(&self->themes, themes);
	if (!busbar_app_set_theme(self, busbar_config_get_text(self->config, "general.theme"), &error))
		g_message("%s", error->message);
	g_task_return_boolean(task, TRUE);
}

static void
on_loaded(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	BusbarApp *self = BUSBAR_APP(g_task_get_source_object(task));
	GError *error = NULL;
	Loaded *loaded = (Loaded *)busbar_io_run_finish(result, &error);

	(void)source;
	if (loaded == NULL)
	{
		g_task_return_error(task, error);
		return;
	}
	g_set_object(&self->config, loaded->config);
	if (loaded->names != NULL)
	{
		g_hash_table_unref(self->names);
		self->names = g_steal_pointer(&loaded->names);
	}
	if (loaded->places != NULL)
	{
		g_hash_table_unref(self->places);
		self->places = g_steal_pointer(&loaded->places);
	}
	loaded_free(loaded);
	busbar_theme_list_async(NULL, g_task_get_cancellable(task), on_themes, g_object_ref(task));
}

/**
 * busbar_app_load_async:
 * @self: an app
 * @cancellable: (nullable): stops it
 * @callback: called when it is done
 * @user_data: for @callback
 *
 * Reads the settings, the user's names and the themes.  Do this first.
 */
void
busbar_app_load_async(
	BusbarApp           *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	Loaded *paths;
	GTask *task;

	g_return_if_fail(BUSBAR_IS_APP(self));

	paths = g_new0(Loaded, 1);
	paths->config_path = g_strdup(self->config_path);
	paths->names_path = g_strdup(self->names_path);
	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_load_async);
	busbar_io_run_async("Settings", load_files, paths, loaded_free, loaded_free, FILE_TIMEOUT, cancellable, on_loaded, task);
}

/**
 * busbar_app_load_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether the files could be looked at in time
 */
gboolean
busbar_app_load_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/* ── notifications ───────────────────────────────────────────────────── */

typedef struct
{
	gchar *title;
	gchar *body;
} Notice;

static void
on_session_bus(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Notice *notice = (Notice *)user_data;
	g_autoptr(GDBusConnection) bus = g_bus_get_finish(result, NULL);
	g_autofree gchar *body = NULL;

	(void)source;
	if (bus != NULL)
	{
		/* the body is read as markup; a device's name must not be */
		body = g_markup_escape_text(notice->body, -1);
		g_dbus_connection_call(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
		                       "org.freedesktop.Notifications", "Notify",
		                       g_variant_new("(susssasa{sv}i)", "busbar", 0, "drive-removable-media-usb", notice->title, body,
		                                     NULL, NULL, -1),
		                       NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
	}
	g_free(notice->title);
	g_free(notice->body);
	g_free(notice);
}

static void
notify_user(
	const gchar *title,
	const gchar *body
){
	Notice *notice = g_new0(Notice, 1);

	notice->title = busbar_clean_text(title);
	notice->body = busbar_clean_text(body);
	g_bus_get(G_BUS_TYPE_SESSION, NULL, on_session_bus, notice);
}

static void
notify_events(
	BusbarApp *self,
	GPtrArray *events
){
	gboolean dropouts = busbar_config_get_bool(self->config, "notify.dropouts");
	gboolean slow = busbar_config_get_bool(self->config, "notify.slow_links");
	gboolean all = busbar_config_get_bool(self->config, "notify.connections");
	guint sent = 0;
	guint i;
	guint k;

	for (i = 0; i < events->len && sent < MAX_NOTICES; i++)
	{
		const BusbarEvent *event = (const BusbarEvent *)g_ptr_array_index(events, i);
		gboolean told = FALSE;

		if (event->kind == BUSBAR_EVENT_DROPOUT && dropouts)
		{
			g_autofree gchar *title = g_strdup_printf("%s dropped out", event->name);

			notify_user(title, "It went away by itself and came back. Check its cable and its port.");
			told = TRUE;
		}
		for (k = 0; k < self->state->issues->len && slow && event->kind == BUSBAR_EVENT_CONNECTED && !told; k++)
		{
			const BusbarIssue *issue = (const BusbarIssue *)g_ptr_array_index(self->state->issues, k);

			if (issue->kind != BUSBAR_ISSUE_SPEED || g_strcmp0(issue->device, event->device) != 0)
				continue;
			notify_user(issue->title, issue->advice);
			told = TRUE;
		}
		if (!told && all && (event->kind == BUSBAR_EVENT_CONNECTED || event->kind == BUSBAR_EVENT_DISCONNECTED))
		{
			g_autofree gchar *title = g_strdup_printf("%s: %s", busbar_event_kind_get_label(event->kind), event->name);

			notify_user(title, event->detail != NULL ? event->detail : "");
			told = TRUE;
		}
		sent += told;
	}
}

/* ── refreshing ──────────────────────────────────────────────────────── */

/* The user's own names and places over what the computer says. */
static void
apply_names(
	BusbarApp      *self,
	BusbarSnapshot *snapshot
){
	guint i;

	for (i = 0; i < snapshot->ports->len; i++)
	{
		BusbarPort *port = (BusbarPort *)g_ptr_array_index(snapshot->ports, i);
		g_autofree gchar *identity = busbar_port_get_identity(port);
		const gchar *place = (const gchar *)g_hash_table_lookup(self->places, identity);

		if (place != NULL)
			(void)busbar_placement_from_name(place, &port->placement);
	}
	for (i = 0; i < snapshot->devices->len; i++)
	{
		BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(snapshot->devices, i);
		const BusbarPort *port = busbar_snapshot_get_port(snapshot, device->port);
		g_autofree gchar *identity = busbar_device_get_identity(device);
		g_autofree gchar *spot = port != NULL ? busbar_port_get_identity(port) : g_strdup(identity);
		const gchar *name = (const gchar *)g_hash_table_lookup(self->names, identity);
		const gchar *place = (const gchar *)g_hash_table_lookup(self->places, spot);

		if (name != NULL)
		{
			g_free(device->name);
			device->name = g_strdup(name);
		}
		if (place != NULL)
			(void)busbar_placement_from_name(place, &device->placement);
	}
}

/* What the log's worker needs and gives back. */
typedef struct
{
	gchar     *folder;
	GPtrArray *fresh;	/* to add */
	GPtrArray *events;	/* the log with it */
	gint64     since;
	guint      most;
	gboolean   records;
	gboolean   wants_lock;
	gint       lock;
} Sync;

static void
sync_free(
	gpointer data
){
	Sync *sync = (Sync *)data;

	g_free(sync->folder);
	g_clear_pointer(&sync->fresh, g_ptr_array_unref);
	g_clear_pointer(&sync->events, g_ptr_array_unref);
	if (sync->lock >= 0)
		close(sync->lock);
	g_free(sync);
}

static gpointer
sync_log(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const Sync *in = (const Sync *)data;
	Sync *out = g_new0(Sync, 1);
	g_autoptr(GError) problem = NULL;

	(void)cancellable;
	(void)error;
	out->lock = in->wants_lock ? busbar_history_try_lock(in->folder) : -1;
	if (in->fresh != NULL && !busbar_history_append(in->folder, in->fresh, &problem))
		g_message("%s", problem->message);
	out->events = busbar_history_load(in->folder, in->since, in->most, in->records);
	return out;
}

/* How long the computer has slept since it started, from two clocks of
 * which one stops meanwhile. */
static gint64
get_slept(void)
{
	struct timespec with;
	struct timespec without;

	clock_gettime(CLOCK_BOOTTIME, &with);
	clock_gettime(CLOCK_MONOTONIC, &without);
	return (gint64)with.tv_sec - (gint64)without.tv_sec;
}

static void
note_sleep(
	BusbarApp *self,
	gint64     now
){
	gint64 slept = get_slept();

	if (slept > self->slept + 1)
		self->woke_at = now;
	self->slept = slept;
}

static void
finish_tasks(
	GPtrArray    *tasks,
	const GError *error
){
	guint i;

	for (i = 0; i < tasks->len; i++)
	{
		GTask *task = (GTask *)g_ptr_array_index(tasks, i);

		if (error != NULL)
			g_task_return_error(task, g_error_copy(error));
		else
			g_task_return_boolean(task, TRUE);
	}
	g_ptr_array_unref(tasks);
}

/* The refresh is over: answer who asked, and start the next one if
 * somebody asked meanwhile. */
static void
end_refresh(
	BusbarApp    *self,
	const GError *error
){
	GPtrArray *done = g_steal_pointer(&self->running);

	g_clear_pointer(&self->scanned, busbar_snapshot_unref);
	if (self->waiting != NULL)
	{
		self->running = g_steal_pointer(&self->waiting);
		start_refresh(self);
	}
	else
		g_object_notify_by_pspec(G_OBJECT(self), props[PROP_BUSY]);
	finish_tasks(done, error);
}

static void
set_state(
	BusbarApp      *self,
	BusbarSnapshot *snapshot,
	GPtrArray      *events
){
	BusbarState *state = busbar_state_new(snapshot, events, self->fleet);

	g_clear_pointer(&self->state, busbar_state_unref);
	self->state = state;
}

/* A new state with @fresh after the events of the last one, for when there
 * is no log file. */
static void
remember(
	BusbarApp      *self,
	BusbarSnapshot *snapshot,
	GPtrArray      *fresh
){
	g_autoptr(GPtrArray) events = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	GPtrArray *old = self->state != NULL ? self->state->events : NULL;
	guint i;

	for (i = 0; old != NULL && i < old->len; i++)
		g_ptr_array_add(events, busbar_event_copy((const BusbarEvent *)g_ptr_array_index(old, i)));
	for (i = 0; fresh != NULL && i < fresh->len; i++)
		g_ptr_array_add(events, busbar_event_copy((const BusbarEvent *)g_ptr_array_index(fresh, i)));
	set_state(self, snapshot, events);
}

static gboolean on_follow(gpointer user_data);

static void
announce(
	BusbarApp *self,
	GPtrArray *fresh
){
	guint i;

	g_signal_emit(self, signals[CHANGED], 0);
	for (i = 0; fresh != NULL && i < fresh->len; i++)
		g_signal_emit(self, signals[EVENT], 0, g_ptr_array_index(fresh, i));
	if (fresh != NULL && self->lock >= 0 && self->root == NULL)
		notify_events(self, fresh);
	/* somebody else records: its lines come a moment after this scan */
	if (self->watching && self->lock < 0 && self->follow == NULL && busbar_config_get_bool(self->config, "history.enabled"))
		self->follow = add_timer(self, FOLLOW_MS, on_follow);
	if (self->watching && *busbar_config_get_text(self->config, "fleet.folder") != '\0' && !self->syncing)
		busbar_app_sync_fleet_async(self, NULL, NULL, NULL);
}

static void
on_synced(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(BusbarApp) self = BUSBAR_APP(user_data);
	g_autoptr(GError) error = NULL;
	Sync *sync = (Sync *)busbar_io_run_finish(result, &error);
	g_autoptr(GPtrArray) fresh = g_steal_pointer(&self->fresh);
	gboolean recorded = self->lock >= 0;

	(void)source;
	if (sync == NULL)
		g_message("The log did not answer: %s", error->message);
	set_state(self, self->scanned, sync != NULL ? sync->events : self->state != NULL ? self->state->events : NULL);
	if (sync != NULL && sync->lock >= 0)
	{
		if (self->watching && self->lock < 0)
		{
			self->lock = sync->lock;
			sync->lock = -1;
		}
	}
	/* from the scan after the lock was taken on: what came before is the
	 * former recorder's, or nobody's, to know */
	self->comparing = self->lock >= 0;
	if (sync != NULL)
		sync_free(sync);
	announce(self, recorded ? fresh : NULL);
	end_refresh(self, NULL);
}

static Sync *
prepare_sync(
	BusbarApp *self,
	gint64     now
){
	Sync *sync = g_new0(Sync, 1);

	sync->folder = g_strdup(self->state_dir);
	sync->since = now - (gint64)busbar_config_get_int(self->config, "history.days") * 24 * 60 * 60;
	sync->most = (guint)busbar_config_get_int(self->config, "history.max_events");
	sync->lock = -1;
	sync->records = self->lock >= 0;
	return sync;
}

static void
on_scanned(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(BusbarApp) self = BUSBAR_APP(user_data);
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) fresh = NULL;
	gboolean keeps = busbar_config_get_bool(self->config, "history.enabled");
	gint64 now;

	self->scanned = busbar_probe_scan_finish(BUSBAR_PROBE(source), result, &error);
	if (self->scanned == NULL)
	{
		end_refresh(self, error);
		return;
	}
	apply_names(self, self->scanned);
	now = self->scanned->taken_at;
	note_sleep(self, now);
	if (self->watching && self->state != NULL && (self->comparing || !keeps))
		fresh = busbar_history_diff(self->state->snapshot, self->scanned, self->state->events, now,
		                            (guint)busbar_config_get_int(self->config, "history.dropout_seconds"),
		                            now - self->woke_at < WAKE_SECONDS);
	if (keeps)
	{
		Sync *sync = prepare_sync(self, now);

		sync->fresh = fresh != NULL ? g_ptr_array_ref(fresh) : NULL;
		sync->wants_lock = self->watching && self->lock < 0;
		self->fresh = g_steal_pointer(&fresh);
		busbar_io_run_async("Log", sync_log, sync, sync_free, sync_free, FILE_TIMEOUT, NULL, on_synced, g_object_ref(self));
		return;
	}
	/* no file: this session's events only */
	remember(self, self->scanned, fresh);
	announce(self, fresh);
	end_refresh(self, NULL);
}

static void
start_refresh(
	BusbarApp *self
){
	busbar_probe_scan_async(self->probe, NULL, on_scanned, g_object_ref(self));
}

/**
 * busbar_app_refresh_async:
 * @self: an app
 * @cancellable: (nullable): stops waiting for it
 * @callback: (nullable): called when there is a new state
 * @user_data: for @callback
 *
 * Scans again.  #BusbarApp::changed follows.
 */
void
busbar_app_refresh_async(
	BusbarApp           *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	GTask *task;

	g_return_if_fail(BUSBAR_IS_APP(self));

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_refresh_async);
	if (self->running != NULL)
	{
		if (self->waiting == NULL)
			self->waiting = g_ptr_array_new_with_free_func(g_object_unref);
		g_ptr_array_add(self->waiting, task);
		return;
	}
	self->running = g_ptr_array_new_with_free_func(g_object_unref);
	g_ptr_array_add(self->running, task);
	g_object_notify_by_pspec(G_OBJECT(self), props[PROP_BUSY]);
	start_refresh(self);
}

/**
 * busbar_app_refresh_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether busbar_app_get_state() is new
 */
gboolean
busbar_app_refresh_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/* ── following another recorder ──────────────────────────────────────── */

static void
on_followed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(BusbarApp) self = BUSBAR_APP(user_data);
	Sync *sync = (Sync *)busbar_io_run_finish(result, NULL);
	GPtrArray *old = self->state != NULL ? self->state->events : NULL;
	const BusbarEvent *last_old = old != NULL && old->len > 0 ? (const BusbarEvent *)g_ptr_array_index(old, old->len - 1) : NULL;
	const BusbarEvent *last_new;

	(void)source;
	if (sync == NULL)
		return;
	last_new = sync->events->len > 0 ? (const BusbarEvent *)g_ptr_array_index(sync->events, sync->events->len - 1) : NULL;
	if (old != NULL && (old->len != sync->events->len || (last_new != NULL && last_new->at != last_old->at)))
	{
		g_autoptr(BusbarSnapshot) snapshot = busbar_snapshot_ref(self->state->snapshot);

		set_state(self, snapshot, sync->events);
		g_signal_emit(self, signals[CHANGED], 0);
	}
	sync_free(sync);
}

static gboolean
on_follow(
	gpointer user_data
){
	BusbarApp *self = BUSBAR_APP(user_data);
	Sync *sync = prepare_sync(self, g_get_real_time() / G_USEC_PER_SEC);

	stop_timer(&self->follow);
	busbar_io_run_async("Log", sync_log, sync, sync_free, sync_free, FILE_TIMEOUT, NULL, on_followed, g_object_ref(self));
	return G_SOURCE_REMOVE;
}

/* ── watching ────────────────────────────────────────────────────────── */

static void
on_hardware_changed(
	gpointer user_data
){
	busbar_app_refresh_async(BUSBAR_APP(user_data), NULL, NULL, NULL);
}

static gboolean
on_periodic(
	gpointer user_data
){
	BusbarApp *self = BUSBAR_APP(user_data);

	if (self->running == NULL)
		busbar_app_refresh_async(self, NULL, NULL, NULL);
	return G_SOURCE_CONTINUE;
}

static void
set_timer(
	BusbarApp *self
){
	gint seconds = busbar_config_get_int(self->config, "general.refresh_seconds");

	stop_timer(&self->periodic);
	if (self->watching && seconds > 0 && self->root == NULL)
		self->periodic = add_timer(self, (guint)seconds * 1000, on_periodic);
}

/**
 * busbar_app_start_watching:
 * @self: an app
 *
 * Refreshes whenever the hardware changes, and records what happens unless
 * another program already does.
 */
void
busbar_app_start_watching(
	BusbarApp *self
){
	g_return_if_fail(BUSBAR_IS_APP(self));

	if (self->watching)
		return;
	self->watching = TRUE;
	/* a folder of files announces nothing */
	if (self->root == NULL)
		self->monitor = busbar_monitor_new(on_hardware_changed, self);
	set_timer(self);
	busbar_app_refresh_async(self, NULL, NULL, NULL);
}

/**
 * busbar_app_stop_watching:
 * @self: an app
 *
 * Ends what busbar_app_start_watching() began, and lets another program
 * record.
 */
void
busbar_app_stop_watching(
	BusbarApp *self
){
	g_return_if_fail(BUSBAR_IS_APP(self));

	self->watching = FALSE;
	self->comparing = FALSE;
	g_clear_pointer(&self->monitor, busbar_monitor_free);
	stop_timer(&self->periodic);
	stop_timer(&self->follow);
	if (self->lock >= 0)
		close(self->lock);
	self->lock = -1;
}

/**
 * busbar_app_is_recording:
 * @self: an app
 *
 * Returns: whether this is the program that writes the log
 */
gboolean
busbar_app_is_recording(
	BusbarApp *self
){
	g_return_val_if_fail(BUSBAR_IS_APP(self), FALSE);

	return self->lock >= 0;
}

/* ── the fleet ───────────────────────────────────────────────────────── */

typedef struct
{
	gchar *folder;
	gchar *file;	/* NULL when this computer is not to be written */
	gchar *text;
} Fleet;

static void
fleet_free(
	gpointer data
){
	Fleet *fleet = (Fleet *)data;

	g_free(fleet->folder);
	g_free(fleet->file);
	g_free(fleet->text);
	g_free(fleet);
}

static gpointer
sync_fleet(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const Fleet *fleet = (const Fleet *)data;

	(void)cancellable;
	if (fleet->file != NULL)
	{
		g_autofree gchar *path = g_build_filename(fleet->folder, fleet->file, NULL);

		if (!busbar_io_write(path, fleet->text, -1, 0644, error))
			return NULL;
	}
	return busbar_fleet_load(fleet->folder);
}

static void
on_fleet(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	BusbarApp *self = BUSBAR_APP(g_task_get_source_object(task));
	GError *error = NULL;
	GPtrArray *fleet = (GPtrArray *)busbar_io_run_finish(result, &error);

	(void)source;
	self->syncing = FALSE;
	if (fleet == NULL)
	{
		g_task_return_error(task, error);
		return;
	}
	g_ptr_array_unref(self->fleet);
	self->fleet = fleet;
	if (self->state != NULL)
	{
		g_autoptr(BusbarSnapshot) snapshot = busbar_snapshot_ref(self->state->snapshot);
		g_autoptr(GPtrArray) events = g_ptr_array_ref(self->state->events);

		set_state(self, snapshot, events);
		g_signal_emit(self, signals[CHANGED], 0);
	}
	g_task_return_boolean(task, TRUE);
}

/**
 * busbar_app_sync_fleet_async:
 * @self: an app, after a refresh
 * @cancellable: (nullable): stops waiting for it
 * @callback: (nullable): called when it is done
 * @user_data: for @callback
 *
 * Writes this computer's summary into the shared folder, unless the
 * settings say not to, and reads the others'.
 */
void
busbar_app_sync_fleet_async(
	BusbarApp           *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	const gchar *folder;
	const gchar *name;
	Fleet *fleet;
	GTask *task;

	g_return_if_fail(BUSBAR_IS_APP(self));

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_sync_fleet_async);
	folder = busbar_config_get_text(self->config, "fleet.folder");
	if (*folder == '\0')
	{
		g_task_return_boolean(task, TRUE);
		g_object_unref(task);
		return;
	}
	fleet = g_new0(Fleet, 1);
	fleet->folder = g_str_has_prefix(folder, "~/") ? g_build_filename(g_get_home_dir(), folder + 2, NULL) : g_strdup(folder);
	name = busbar_config_get_text(self->config, "fleet.name");
	if (*name == '\0')
		name = self->state != NULL ? self->state->snapshot->host : NULL;
	if (self->state != NULL && name != NULL && busbar_config_get_bool(self->config, "fleet.publish"))
	{
		fleet->file = busbar_fleet_file_name(name);
		fleet->text = busbar_page_to_data(BUSBAR_PAGE_SUMMARY, self->state, NULL, FALSE, NULL);
	}
	self->syncing = TRUE;
	busbar_io_run_async("Fleet", sync_fleet, fleet, fleet_free, (GDestroyNotify)g_ptr_array_unref, FILE_TIMEOUT, cancellable,
	                    on_fleet, task);
}

/**
 * busbar_app_sync_fleet_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether the folder could be used
 */
gboolean
busbar_app_sync_fleet_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/* ── settings ────────────────────────────────────────────────────────── */

/* One value to put in a file. */
typedef struct
{
	gchar            *path;
	gchar            *section;
	gchar            *key;
	gchar            *value;
	BusbarConfigKind  kind;
} Change;

static void
change_free(
	gpointer data
){
	Change *change = (Change *)data;

	g_free(change->path);
	g_free(change->section);
	g_free(change->key);
	g_free(change->value);
	g_free(change);
}

static Change *
change_new(
	const gchar      *path,
	const gchar      *section,
	const gchar      *key,
	const gchar      *value,
	BusbarConfigKind  kind
){
	Change *change = g_new0(Change, 1);

	change->path = g_strdup(path);
	change->section = g_strdup(section);
	change->key = g_strdup(key);
	change->value = g_strdup(value);
	change->kind = kind;
	return change;
}

static gpointer
write_change(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const Change *change = (const Change *)data;

	(void)cancellable;
	return GINT_TO_POINTER(busbar_yaml_set(change->path, change->section, change->key, change->value, change->kind, error));
}

static void
on_configured(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	GError *error = NULL;

	(void)source;
	if (busbar_io_run_finish(result, &error) == NULL)
		g_task_return_error(task, error);
	else
		g_task_return_boolean(task, TRUE);
}

/**
 * busbar_app_configure_async:
 * @self: an app
 * @name: a setting, as "general.theme"
 * @value: its new value
 * @cancellable: (nullable): stops waiting for it
 * @callback: (nullable): called when the file is written
 * @user_data: for @callback
 *
 * Changes a setting now and in the file, whose comments are kept.
 */
void
busbar_app_configure_async(
	BusbarApp           *self,
	const gchar         *name,
	const gchar         *value,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	const BusbarConfigKey *keys;
	g_auto(GStrv) parts = NULL;
	GError *error = NULL;
	GTask *task;
	guint n;
	guint i;

	g_return_if_fail(BUSBAR_IS_APP(self) && name != NULL && value != NULL);

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_configure_async);
	if ((strcmp(name, "general.theme") == 0 && !busbar_app_set_theme(self, value, &error)) ||
	    !busbar_config_set(self->config, name, value, &error))
	{
		g_task_return_error(task, error);
		g_object_unref(task);
		return;
	}
	if (strcmp(name, "general.refresh_seconds") == 0)
		set_timer(self);
	keys = busbar_config_get_keys(&n);
	for (i = 0; strcmp(keys[i].name, name) != 0; i++)
		;
	parts = g_strsplit(name, ".", 2);
	busbar_io_run_async("Settings", write_change,
	                    change_new(self->config_path, parts[0], parts[1], busbar_config_get_text(self->config, name), keys[i].kind),
	                    change_free, NULL, FILE_TIMEOUT, cancellable, on_configured, task);
	g_signal_emit(self, signals[CHANGED], 0);
}

/**
 * busbar_app_configure_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether the setting exists, takes the value and was written
 */
gboolean
busbar_app_configure_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/* ── names and places ────────────────────────────────────────────────── */

static BusbarDevice *
find_device(
	BusbarApp    *self,
	const gchar  *text,
	GError      **error
){
	if (self->state == NULL)
	{
		g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_FAILED, "Nothing was scanned yet");
		return NULL;
	}
	return busbar_snapshot_find_device(self->state->snapshot, text, error);
}

static void
on_named_refreshed(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	GError *error = NULL;

	if (busbar_app_refresh_finish(BUSBAR_APP(source), result, &error))
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
}

static void
on_named(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	BusbarApp *self = BUSBAR_APP(g_task_get_source_object(task));
	const Change *change = (const Change *)g_task_get_task_data(task);
	GHashTable *table = strcmp(change->section, "names") == 0 ? self->names : self->places;
	GError *error = NULL;

	(void)source;
	if (busbar_io_run_finish(result, &error) == NULL)
	{
		g_task_return_error(task, error);
		return;
	}
	if (change->value != NULL)
		g_hash_table_insert(table, g_strdup(change->key), g_strdup(change->value));
	else
		g_hash_table_remove(table, change->key);
	busbar_app_refresh_async(self, NULL, on_named_refreshed, g_steal_pointer(&task));
}

/* Takes @task. */
static void
save_name(
	BusbarApp   *self,
	GTask       *task,
	const gchar *section,
	const gchar *key,
	const gchar *value
){
	g_task_set_task_data(task, change_new(self->names_path, section, key, value, BUSBAR_CONFIG_TEXT), change_free);
	busbar_io_run_async("Names", write_change, change_new(self->names_path, section, key, value, BUSBAR_CONFIG_TEXT), change_free,
	                    NULL, FILE_TIMEOUT, g_task_get_cancellable(task), on_named, task);
}

/**
 * busbar_app_rename_async:
 * @self: an app, after a refresh
 * @device: a device's handle or name
 * @name: (nullable): its new name; %NULL or "" for its own
 * @cancellable: (nullable): stops waiting for it
 * @callback: (nullable): called when the state has the name
 * @user_data: for @callback
 *
 * Gives a device a name of the user's.  It is kept for the device, in
 * whatever port it is, when the device has a serial number.
 */
void
busbar_app_rename_async(
	BusbarApp           *self,
	const gchar         *device,
	const gchar         *name,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	g_autofree gchar *clean = NULL;
	g_autofree gchar *identity = NULL;
	GError *error = NULL;
	BusbarDevice *found;
	GTask *task;

	g_return_if_fail(BUSBAR_IS_APP(self) && device != NULL);

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_rename_async);
	found = find_device(self, device, &error);
	if (found == NULL)
	{
		g_task_return_error(task, error);
		g_object_unref(task);
		return;
	}
	clean = busbar_clean_text(name);
	g_strstrip(clean);
	if (g_utf8_strlen(clean, -1) > 100)
	{
		g_task_return_new_error(task, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "A name can have 100 characters at most");
		g_object_unref(task);
		return;
	}
	identity = busbar_device_get_identity(found);
	/* its own name is no name of the user's */
	save_name(self, task, "names", identity, *clean != '\0' && g_strcmp0(clean, found->model) != 0 ? clean : NULL);
}

/**
 * busbar_app_rename_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether it has its new name
 */
gboolean
busbar_app_rename_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/**
 * busbar_app_place_async:
 * @self: an app, after a refresh
 * @device: a device's handle or name
 * @placement: where it is; %BUSBAR_PLACEMENT_UNKNOWN to let busbar say
 * @cancellable: (nullable): stops waiting for it
 * @callback: (nullable): called when the state has it
 * @user_data: for @callback
 *
 * Says where the port that a device is in sits on the case.  It is kept
 * for the port, so the next device in it gets it too.
 */
void
busbar_app_place_async(
	BusbarApp           *self,
	const gchar         *device,
	BusbarPlacement      placement,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	g_autofree gchar *identity = NULL;
	g_autofree gchar *place = NULL;
	GError *error = NULL;
	const BusbarPort *port;
	BusbarDevice *found;
	GTask *task;

	g_return_if_fail(BUSBAR_IS_APP(self) && device != NULL);

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_place_async);
	found = find_device(self, device, &error);
	if (found == NULL)
	{
		g_task_return_error(task, error);
		g_object_unref(task);
		return;
	}
	port = busbar_snapshot_get_port(self->state->snapshot, found->port);
	identity = port != NULL ? busbar_port_get_identity(port) : busbar_device_get_identity(found);
	if (placement != BUSBAR_PLACEMENT_UNKNOWN)
		place = g_ascii_strdown(busbar_placement_get_label(placement), -1);
	save_name(self, task, "places", identity, place);
}

/**
 * busbar_app_place_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether the port has its new place
 */
gboolean
busbar_app_place_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/* ── ejecting ────────────────────────────────────────────────────────── */

/* On a worker: the line that tells whoever records that the drive's
 * leaving is wanted. */
static gpointer
write_marker(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const Sync *sync = (const Sync *)data;

	(void)cancellable;
	return GINT_TO_POINTER(busbar_history_append(sync->folder, sync->fresh, error));
}

/* Right before the drive goes. */
static void
before_gone(
	gpointer unused,
	gpointer user_data
){
	GTask *task = G_TASK(user_data);
	BusbarApp *self = BUSBAR_APP(g_task_get_source_object(task));
	const BusbarEvent *event = (const BusbarEvent *)g_task_get_task_data(task);
	g_autoptr(GPtrArray) fresh = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	Sync *sync;

	(void)unused;
	g_ptr_array_add(fresh, busbar_event_copy(event));
	if (!busbar_config_get_bool(self->config, "history.enabled"))
	{
		g_autoptr(BusbarSnapshot) snapshot = busbar_snapshot_ref(self->state->snapshot);

		remember(self, snapshot, fresh);
		return;
	}
	sync = prepare_sync(self, event->at);
	sync->fresh = g_ptr_array_ref(fresh);
	busbar_io_run_async("Log", write_marker, sync, sync_free, NULL, FILE_TIMEOUT, NULL, NULL, NULL);
}

static void
on_ejected(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	GError *error = NULL;

	(void)source;
	if (busbar_eject_finish(result, &error))
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
}

/**
 * busbar_app_eject_async:
 * @self: an app, after a refresh
 * @device: a drive's handle or name
 * @cancellable: (nullable): stops it before its next step
 * @callback: called when the drive can be unplugged, or why not
 * @user_data: for @callback
 *
 * Unmounts a removable drive and turns it off.  Ask the user first.
 */
void
busbar_app_eject_async(
	BusbarApp           *self,
	const gchar         *device,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	GError *error = NULL;
	BusbarDevice *found;
	GTask *task;

	g_return_if_fail(BUSBAR_IS_APP(self) && device != NULL);

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_app_eject_async);
	found = find_device(self, device, &error);
	if (found != NULL && (!found->is_removable || found->block == NULL || self->root != NULL))
		g_set_error(&error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_SUPPORTED, "%s is not a drive that can be ejected", found->name);
	if (error != NULL)
	{
		g_task_return_error(task, error);
		g_object_unref(task);
		return;
	}
	g_task_set_task_data(task, busbar_event_new(g_get_real_time() / G_USEC_PER_SEC, BUSBAR_EVENT_EJECTED, found->handle, found->name,
	                                            busbar_bus_get_label(found->bus), NULL), (GDestroyNotify)busbar_event_free);
	busbar_eject_async(found->block, before_gone, task, cancellable, on_ejected, task);
}

/**
 * busbar_app_eject_finish:
 * @self: an app
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether the drive can be unplugged
 */
gboolean
busbar_app_eject_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), FALSE);

	return g_task_propagate_boolean(G_TASK(result), error);
}

/**
 * busbar_app_get_search_uri:
 * @self: an app, after a refresh
 * @device: a device's handle or name
 * @error: return location for an error
 *
 * Where to read about a device.  busbar itself never goes there; a client
 * opens it when the user asks.
 *
 * Returns: (transfer full) (nullable): the address
 */
gchar *
busbar_app_get_search_uri(
	BusbarApp    *self,
	const gchar  *device,
	GError      **error
){
	const gchar *pattern;
	const gchar *mark;
	BusbarDevice *found;
	g_autoptr(GString) words = NULL;
	g_autofree gchar *escaped = NULL;

	g_return_val_if_fail(BUSBAR_IS_APP(self) && device != NULL, NULL);

	found = find_device(self, device, error);
	if (found == NULL)
		return NULL;
	pattern = busbar_config_get_text(self->config, "search.url");
	mark = strstr(pattern, "%s");
	if (mark == NULL || (!g_str_has_prefix(pattern, "https://") && !g_str_has_prefix(pattern, "http://")))
	{
		g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "search.url needs to start with https:// and hold %s");
		return NULL;
	}
	words = g_string_new(NULL);
	if (found->maker != NULL && strstr(found->model, found->maker) == NULL)
		g_string_append_printf(words, "%s ", found->maker);
	g_string_append(words, found->model);
	/* the numbers are what finds a driver */
	if (!found->has_driver && found->vendor_id != 0)
		g_string_append_printf(words, " %04x:%04x linux driver", found->vendor_id, found->product_id);
	escaped = g_uri_escape_string(words->str, NULL, FALSE);
	return g_strdup_printf("%.*s%s%s", (gint)(mark - pattern), pattern, escaped, mark + 2);
}

/* ── what it holds ───────────────────────────────────────────────────── */

/**
 * busbar_app_get_state:
 * @self: an app
 *
 * Returns: (transfer none) (nullable): the newest state, %NULL before the
 *   first refresh
 */
BusbarState *
busbar_app_get_state(
	BusbarApp *self
){
	g_return_val_if_fail(BUSBAR_IS_APP(self), NULL);

	return self->state;
}

/**
 * busbar_app_get_config:
 * @self: an app
 *
 * Returns: (transfer none): the settings
 */
BusbarConfig *
busbar_app_get_config(
	BusbarApp *self
){
	g_return_val_if_fail(BUSBAR_IS_APP(self), NULL);

	return self->config;
}

/**
 * busbar_app_get_config_path:
 * @self: an app
 *
 * Returns: (transfer none): where the settings are kept
 */
const gchar *
busbar_app_get_config_path(
	BusbarApp *self
){
	g_return_val_if_fail(BUSBAR_IS_APP(self), NULL);

	return self->config_path;
}

/**
 * busbar_app_get_themes:
 * @self: an app
 *
 * Returns: (transfer none): every #BusbarTheme
 */
GListModel *
busbar_app_get_themes(
	BusbarApp *self
){
	g_return_val_if_fail(BUSBAR_IS_APP(self), NULL);

	return self->themes;
}

/**
 * busbar_app_get_theme:
 * @self: an app
 *
 * Returns: (transfer none): the theme in use
 */
BusbarTheme *
busbar_app_get_theme(
	BusbarApp *self
){
	g_return_val_if_fail(BUSBAR_IS_APP(self), NULL);

	return self->theme;
}

/**
 * busbar_app_set_theme:
 * @self: an app
 * @name: a theme's name
 * @error: return location for an error
 *
 * Uses a theme for now, without saving it.
 *
 * Returns: whether there is one of that name
 */
gboolean
busbar_app_set_theme(
	BusbarApp    *self,
	const gchar  *name,
	GError      **error
){
	guint i;

	g_return_val_if_fail(BUSBAR_IS_APP(self) && name != NULL, FALSE);

	for (i = 0; i < g_list_model_get_n_items(self->themes); i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(self->themes, i);

		if (strcmp(busbar_theme_get_name(theme), name) != 0)
			continue;
		if (g_set_object(&self->theme, theme))
			g_object_notify_by_pspec(G_OBJECT(self), props[PROP_THEME]);
		return TRUE;
	}
	g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND, "There is no theme \"%s\". `busbar themes` lists them", name);
	return FALSE;
}

/* ── the object ──────────────────────────────────────────────────────── */

/**
 * busbar_app_new:
 * @root: (nullable): a folder to read instead of this computer, for tests
 *
 * Returns: (transfer full): an app; call busbar_app_load_async() next
 */
BusbarApp *
busbar_app_new(
	const gchar *root
){
	return (BusbarApp *)g_object_new(BUSBAR_TYPE_APP, "root", root, NULL);
}

static void
busbar_app_get_property(
	GObject    *object,
	guint       id,
	GValue     *value,
	GParamSpec *pspec
){
	BusbarApp *self = BUSBAR_APP(object);

	switch (id)
	{
	case PROP_ROOT:
		g_value_set_string(value, self->root);
		break;
	case PROP_BUSY:
		g_value_set_boolean(value, self->running != NULL);
		break;
	case PROP_THEME:
		g_value_set_object(value, self->theme);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
		break;
	}
}

static void
busbar_app_set_property(
	GObject      *object,
	guint         id,
	const GValue *value,
	GParamSpec   *pspec
){
	BusbarApp *self = BUSBAR_APP(object);

	if (id == PROP_ROOT)
		self->root = g_value_dup_string(value);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
}

static void
busbar_app_constructed(
	GObject *object
){
	BusbarApp *self = BUSBAR_APP(object);

	G_OBJECT_CLASS(busbar_app_parent_class)->constructed(object);
	self->probe = busbar_probe_new(self->root);
}

static void
busbar_app_dispose(
	GObject *object
){
	busbar_app_stop_watching(BUSBAR_APP(object));
	G_OBJECT_CLASS(busbar_app_parent_class)->dispose(object);
}

static void
busbar_app_finalize(
	GObject *object
){
	BusbarApp *self = BUSBAR_APP(object);

	g_free(self->root);
	g_free(self->config_path);
	g_free(self->names_path);
	g_free(self->state_dir);
	g_clear_object(&self->probe);
	g_clear_object(&self->config);
	g_hash_table_unref(self->names);
	g_hash_table_unref(self->places);
	g_clear_object(&self->themes);
	g_clear_object(&self->theme);
	g_clear_pointer(&self->state, busbar_state_unref);
	g_ptr_array_unref(self->fleet);
	g_clear_pointer(&self->fresh, g_ptr_array_unref);
	g_main_context_unref(self->context);
	G_OBJECT_CLASS(busbar_app_parent_class)->finalize(object);
}

static void
busbar_app_class_init(
	BusbarAppClass *klass
){
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->get_property = busbar_app_get_property;
	object_class->set_property = busbar_app_set_property;
	object_class->constructed = busbar_app_constructed;
	object_class->dispose = busbar_app_dispose;
	object_class->finalize = busbar_app_finalize;

	/**
	 * BusbarApp:root:
	 *
	 * A folder that is read instead of this computer.
	 */
	props[PROP_ROOT] = g_param_spec_string("root", NULL, NULL, NULL,
	                                       G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	/**
	 * BusbarApp:busy:
	 *
	 * Whether a scan runs.
	 */
	props[PROP_BUSY] = g_param_spec_boolean("busy", NULL, NULL, FALSE, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	/**
	 * BusbarApp:theme:
	 *
	 * The theme in use.
	 */
	props[PROP_THEME] = g_param_spec_object("theme", NULL, NULL, BUSBAR_TYPE_THEME, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties(object_class, N_PROPS, props);

	/**
	 * BusbarApp::changed:
	 * @self: the app
	 *
	 * There is a new state, or a setting changed: draw again.
	 */
	signals[CHANGED] = g_signal_new("changed", BUSBAR_TYPE_APP, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	/**
	 * BusbarApp::event:
	 * @self: the app
	 * @event: what happened
	 *
	 * Something was plugged in or out while this program records.
	 */
	signals[EVENT] = g_signal_new("event", BUSBAR_TYPE_APP, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, BUSBAR_TYPE_EVENT);
}

static void
busbar_app_init(
	BusbarApp *self
){
	self->config_path = g_build_filename(g_get_user_config_dir(), "busbar", "config.yaml", NULL);
	self->names_path = g_build_filename(g_get_user_config_dir(), "busbar", "names.yaml", NULL);
	self->state_dir = g_build_filename(g_get_user_state_dir(), "busbar", NULL);
	self->config = busbar_config_new();
	self->names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->places = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->themes = busbar_theme_list_builtin();
	self->theme = busbar_theme_get_builtin(NULL);
	self->fleet = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_machine_free);
	self->context = g_main_context_ref_thread_default();
	self->slept = get_slept();
	self->lock = -1;
}
