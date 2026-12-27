/* busbar-probe.c - scans the computer, never on the calling thread
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every collector gets a worker thread and a deadline.  One that misses
 * it costs its own facts and a note; the scan still finishes.  Its thread
 * may be stuck in the kernel for good (a dying disk does that), so it is
 * not started again until the old one comes back.
 */

#include "probe/busbar-probe-private.h"
#include "util/busbar-io-private.h"

#include <stdlib.h>
#include <string.h>

#define DEFAULT_TIMEOUT_MS 5000

/* One collector.  It outlives the probe while a thread still runs it. */
typedef struct
{
	gatomicrefcount    refs;
	gchar             *name;
	BusbarCollectFunc  func;
	gint               busy;	/* atomic: a thread is in it */
} Collector;

struct _BusbarProbe
{
	GObject    parent_instance;
	gchar     *root;
	guint      timeout_ms;
	GPtrArray *collectors;
};

enum
{
	PROP_0,
	PROP_ROOT,
	PROP_TIMEOUT,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

G_DEFINE_FINAL_TYPE(BusbarProbe, busbar_probe, G_TYPE_OBJECT)

static void
collector_unref(
	gpointer data
){
	Collector *self = (Collector *)data;

	if (!g_atomic_ref_count_dec(&self->refs))
		return;
	g_free(self->name);
	g_free(self);
}

/* ── one collector on its thread ─────────────────────────────────────── */

typedef struct
{
	Collector *collector;
	gchar     *root;
	gboolean   is_live;
} Job;

static void
job_free(
	gpointer data
){
	Job *job = (Job *)data;

	collector_unref(job->collector);
	g_free(job->root);
	g_free(job);
}

static gpointer
collect(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	Job *job = (Job *)data;
	BusbarSource source;
	BusbarPart *part;
	gchar *real;

	(void)error;
	/* links are compared with the root, so it must hold none itself */
	real = *job->root != '\0' ? realpath(job->root, NULL) : NULL;
	source.root = real != NULL ? real : job->root;
	source.is_live = job->is_live;
	source.cancellable = cancellable;
	part = busbar_part_new();
	job->collector->func(&source, part);
	free(real);
	/* before the caller hears of it, so that it may scan again at once */
	g_atomic_int_set(&job->collector->busy, 0);
	return part;
}

/* ── one scan ────────────────────────────────────────────────────────── */

typedef struct
{
	GPtrArray *parts;	/* BusbarPart, in the order of the collectors */
	GPtrArray *notes;
	gchar     *host;
	guint      waiting;
} Scan;

typedef struct
{
	GTask *task;
	gchar *name;
	guint  index;
} Pending;

static void
part_or_null_free(
	gpointer data
){
	g_clear_pointer((BusbarPart **)&data, busbar_part_free);
}

static void
scan_free(
	gpointer data
){
	Scan *scan = (Scan *)data;

	g_ptr_array_unref(scan->parts);
	g_ptr_array_unref(scan->notes);
	g_free(scan->host);
	g_free(scan);
}

static void
scan_finish(
	GTask *task
){
	Scan *scan = (Scan *)g_task_get_task_data(task);
	BusbarSnapshot *snapshot;
	guint i;

	if (g_task_return_error_if_cancelled(task))
		return;
	for (i = 0; i < scan->parts->len; i++)
		if (g_ptr_array_index(scan->parts, i) == NULL)
			g_ptr_array_remove_index(scan->parts, i--);
	snapshot = busbar_assemble(scan->parts);
	while (scan->notes->len > 0)
		g_ptr_array_add(snapshot->notes, g_ptr_array_steal_index(scan->notes, 0));
	snapshot->host = g_steal_pointer(&scan->host);
	g_task_return_pointer(task, snapshot, (GDestroyNotify)busbar_snapshot_unref);
}

static void
on_collected(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Pending *pending = (Pending *)user_data;
	g_autoptr(GTask) task = pending->task;
	g_autoptr(GError) error = NULL;
	Scan *scan = (Scan *)g_task_get_task_data(task);
	BusbarPart *part;

	(void)source;
	part = (BusbarPart *)busbar_io_run_finish(result, &error);
	if (part != NULL)
		g_ptr_array_index(scan->parts, pending->index) = part;
	else if (g_error_matches(error, BUSBAR_ERROR, BUSBAR_ERROR_TIMED_OUT))
		g_ptr_array_add(scan->notes, g_strdup_printf("%s did not answer in time and is left out.", pending->name));
	else if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		g_ptr_array_add(scan->notes, g_strdup_printf("%s could not be read: %s", pending->name, error->message));
	g_free(pending->name);
	g_free(pending);
	if (--scan->waiting == 0)
		scan_finish(task);
}

/**
 * busbar_probe_scan_async:
 * @self: a probe
 * @cancellable: (nullable): stops the scan
 * @callback: called on the caller's main context when it is done
 * @user_data: for @callback
 *
 * Reads everything there is to know, on worker threads.  It takes at most
 * as long as #BusbarProbe:timeout; what did not answer by then is named in
 * the snapshot's notes.
 */
void
busbar_probe_scan_async(
	BusbarProbe         *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	g_autoptr(GTask) task = NULL;
	Scan *scan;
	guint i;

	g_return_if_fail(BUSBAR_IS_PROBE(self));

	task = g_task_new(self, cancellable, callback, user_data);
	g_task_set_source_tag(task, busbar_probe_scan_async);
	scan = g_new0(Scan, 1);
	scan->parts = g_ptr_array_new_with_free_func(part_or_null_free);
	scan->notes = g_ptr_array_new_with_free_func(g_free);
	scan->host = g_strdup(g_get_host_name());
	g_ptr_array_set_size(scan->parts, (gint)self->collectors->len);
	/* one more than there are, so that it cannot finish in this loop */
	scan->waiting = 1;
	g_task_set_task_data(task, scan, scan_free);

	for (i = 0; i < self->collectors->len; i++)
	{
		Collector *collector = (Collector *)g_ptr_array_index(self->collectors, i);
		Pending *pending;
		Job *job;

		if (!g_atomic_int_compare_and_exchange(&collector->busy, 0, 1))
		{
			g_ptr_array_add(scan->notes, g_strdup_printf("%s is still busy with an earlier scan and is left out.",
			                                             collector->name));
			continue;
		}
		job = g_new0(Job, 1);
		g_atomic_ref_count_inc(&collector->refs);
		job->collector = collector;
		job->root = g_strdup(self->root);
		job->is_live = *self->root == '\0';
		pending = g_new0(Pending, 1);
		pending->task = (GTask *)g_object_ref(task);
		pending->name = g_strdup(collector->name);
		pending->index = i;
		scan->waiting++;
		busbar_io_run_async(collector->name, collect, job, job_free, (GDestroyNotify)busbar_part_free,
		                    self->timeout_ms, cancellable, on_collected, pending);
	}
	if (--scan->waiting == 0)
		scan_finish(task);
}

/**
 * busbar_probe_scan_finish:
 * @self: a probe
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): what was found; %NULL when the scan
 *   was cancelled
 */
BusbarSnapshot *
busbar_probe_scan_finish(
	BusbarProbe   *self,
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, self), NULL);

	return (BusbarSnapshot *)g_task_propagate_pointer(G_TASK(result), error);
}

/* ── the object ──────────────────────────────────────────────────────── */

void
busbar_probe_add_collector(
	BusbarProbe       *self,
	const gchar       *name,
	BusbarCollectFunc  func
){
	Collector *collector;

	collector = g_new0(Collector, 1);
	g_atomic_ref_count_init(&collector->refs);
	collector->name = g_strdup(name);
	collector->func = func;
	g_ptr_array_add(self->collectors, collector);
}

static void
busbar_probe_get_property(
	GObject    *object,
	guint       id,
	GValue     *value,
	GParamSpec *pspec
){
	BusbarProbe *self = BUSBAR_PROBE(object);

	switch (id)
	{
	case PROP_ROOT:
		g_value_set_string(value, self->root);
		break;
	case PROP_TIMEOUT:
		g_value_set_uint(value, self->timeout_ms);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
	}
}

static void
busbar_probe_set_property(
	GObject      *object,
	guint         id,
	const GValue *value,
	GParamSpec   *pspec
){
	BusbarProbe *self = BUSBAR_PROBE(object);
	const gchar *root;

	switch (id)
	{
	case PROP_ROOT:
		root = g_value_get_string(value);
		g_free(self->root);
		self->root = g_strdup(root != NULL && strcmp(root, "/") != 0 ? root : "");
		/* paths are joined to it, and each starts with a slash */
		while (g_str_has_suffix(self->root, "/"))
			self->root[strlen(self->root) - 1] = '\0';
		break;
	case PROP_TIMEOUT:
		self->timeout_ms = g_value_get_uint(value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, id, pspec);
	}
}

static void
busbar_probe_finalize(
	GObject *object
){
	BusbarProbe *self = BUSBAR_PROBE(object);

	g_free(self->root);
	g_ptr_array_unref(self->collectors);
	G_OBJECT_CLASS(busbar_probe_parent_class)->finalize(object);
}

static void
busbar_probe_class_init(
	BusbarProbeClass *klass
){
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->get_property = busbar_probe_get_property;
	object_class->set_property = busbar_probe_set_property;
	object_class->finalize = busbar_probe_finalize;

	/**
	 * BusbarProbe:root:
	 *
	 * A folder that stands in for "/", with /sys, /proc and /run in it;
	 * empty for the computer itself.  With a folder, only files are read:
	 * no D-Bus, no device nodes and no programs.
	 */
	props[PROP_ROOT] = g_param_spec_string("root", NULL, NULL, "",
	                                       G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS);
	/**
	 * BusbarProbe:timeout:
	 *
	 * How long one part of a scan may take, in milliseconds.
	 */
	props[PROP_TIMEOUT] = g_param_spec_uint("timeout", NULL, NULL, 10, 600000, DEFAULT_TIMEOUT_MS,
	                                        G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties(object_class, N_PROPS, props);
}

static void
busbar_probe_init(
	BusbarProbe *self
){
	self->root = g_strdup("");
	self->collectors = g_ptr_array_new_with_free_func(collector_unref);
	busbar_probe_add_collector(self, "The system", busbar_collect_system);
	busbar_probe_add_collector(self, "USB", busbar_collect_usb);
	busbar_probe_add_collector(self, "PCI", busbar_collect_pci);
	busbar_probe_add_collector(self, "Storage", busbar_collect_storage);
	busbar_probe_add_collector(self, "Drive health", busbar_collect_health);
	busbar_probe_add_collector(self, "Displays", busbar_collect_displays);
	busbar_probe_add_collector(self, "Network", busbar_collect_network);
	busbar_probe_add_collector(self, "Bluetooth", busbar_collect_bluetooth);
	busbar_probe_add_collector(self, "Power", busbar_collect_power);
}

/**
 * busbar_probe_new:
 * @root: (nullable): a folder that stands in for "/", or %NULL
 *
 * Returns: (transfer full): a probe
 */
BusbarProbe *
busbar_probe_new(
	const gchar *root
){
	return (BusbarProbe *)g_object_new(BUSBAR_TYPE_PROBE, "root", root, NULL);
}
