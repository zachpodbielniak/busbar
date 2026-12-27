/* busbar-history.c - what happened between two scans, and its log
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * The log is a file of JSON lines.  Two locks guard it.  `recorder.lock`
 * is held for as long as a program records, so that one does and every
 * other only reads.  `events.lock` is held for a moment around each
 * change, because `busbar eject` adds a line without being the recorder.
 */

#include "busbar.h"
#include "history/busbar-history-private.h"
#include "util/busbar-io-private.h"

#include <errno.h>
#include <fcntl.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#define MAX_LOG (64 * 1024 * 1024)
#define EJECT_SECONDS 60	/* a drive is gone soon after it was ejected */

/* ── what happened ───────────────────────────────────────────────────── */

static const BusbarDevice *
find_connected(
	const BusbarSnapshot *snapshot,
	const gchar          *handle
){
	const BusbarDevice *device = busbar_snapshot_get_device(snapshot, handle);

	return device != NULL && device->is_connected ? device : NULL;
}

/* When @handle went away without being ejected, less than @window ago;
 * 0 when it did not. */
static gint64
find_unwanted_leave(
	GPtrArray   *log,
	const gchar *handle,
	gint64       now,
	guint        window
){
	gint64 left = 0;
	guint i;

	for (i = log != NULL ? log->len : 0; i > 0; i--)
	{
		const BusbarEvent *event = (const BusbarEvent *)g_ptr_array_index(log, i - 1);

		if (event->at < now - (gint64)window - EJECT_SECONDS)
			break;
		if (g_strcmp0(event->device, handle) != 0)
			continue;
		if (left == 0)
		{
			if (event->kind != BUSBAR_EVENT_DISCONNECTED || event->at < now - (gint64)window)
				return 0;
			left = event->at;
		}
		else
			return event->kind == BUSBAR_EVENT_EJECTED ? 0 : left;
	}
	return left;
}

static BusbarEvent *
make_event(
	const BusbarSnapshot *snapshot,
	const BusbarDevice   *device,
	BusbarEventKind       kind,
	gint64                now
){
	const BusbarPort *port = busbar_snapshot_get_port(snapshot, device->port);
	g_autofree gchar *speed = busbar_speed_to_string(&device->running);
	g_autofree gchar *detail = NULL;

	if (port != NULL && speed != NULL && kind == BUSBAR_EVENT_CONNECTED)
		detail = g_strdup_printf("%s, %s", port->name, speed);
	else
		detail = g_strdup(port != NULL ? port->name : speed);
	return busbar_event_new(now, kind, device->handle, device->name, busbar_bus_get_label(device->bus), detail);
}

/* What came, went and changed its speed.  @woke says that the computer
 * just slept: everything on USB leaves and returns then, and none of it is
 * a dropout. */
GPtrArray *
busbar_history_diff(
	const BusbarSnapshot *before,
	const BusbarSnapshot *after,
	GPtrArray            *log,
	gint64                now,
	guint                 window,
	gboolean              woke
){
	GPtrArray *events = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	guint i;

	for (i = 0; i < before->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(before->devices, i);

		if (device->is_connected && !device->is_hidden && find_connected(after, device->handle) == NULL)
			g_ptr_array_add(events, make_event(before, device, BUSBAR_EVENT_DISCONNECTED, now));
	}
	for (i = 0; i < after->devices->len; i++)
	{
		const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(after->devices, i);
		const BusbarDevice *was;
		gint64 left;

		if (!device->is_connected || device->is_hidden)
			continue;
		was = find_connected(before, device->handle);
		if (was == NULL)
		{
			left = device->kind == BUSBAR_KIND_STORAGE && !woke ? find_unwanted_leave(log, device->handle, now, window) : 0;
			g_ptr_array_add(events, make_event(after, device, BUSBAR_EVENT_CONNECTED, now));
			if (left > 0)
			{
				BusbarEvent *event = make_event(after, device, BUSBAR_EVENT_DROPOUT, now);

				event->seconds = (guint)MAX(now - left, 1);
				g_free(event->detail);
				event->detail = g_strdup_printf("gone for %u s", event->seconds);
				g_ptr_array_add(events, event);
			}
		}
		/* a graphics card lowers its link when idle: no news */
		else if (!device->idles_down && busbar_speed_is_known(&was->running) && busbar_speed_is_known(&device->running) &&
		         !busbar_speed_equal(&was->running, &device->running))
		{
			g_autofree gchar *from = busbar_speed_to_string(&was->running);
			g_autofree gchar *to = busbar_speed_to_string(&device->running);
			BusbarEvent *event = make_event(after, device, BUSBAR_EVENT_SPEED, now);

			g_free(event->detail);
			event->detail = g_strdup_printf("%s to %s", from, to);
			g_ptr_array_add(events, event);
		}
	}
	return events;
}

/* ── one line each ───────────────────────────────────────────────────── */

/**
 * busbar_event_to_json:
 * @event: an event
 *
 * Returns: (transfer full): the event as one line of JSON, as in the log
 */
gchar *
busbar_event_to_json(
	const BusbarEvent *event
){
	g_autoptr(JsonBuilder) json = json_builder_new();
	g_autoptr(JsonNode) root = NULL;
	const struct { const gchar *name; const gchar *value; } texts[] =
	{
		{ "kind", busbar_event_kind_get_name(event->kind) }, { "device", event->device }, { "name", event->name },
		{ "bus", event->bus }, { "detail", event->detail }
	};
	guint i;

	json_builder_begin_object(json);
	json_builder_set_member_name(json, "at");
	json_builder_add_int_value(json, event->at);
	for (i = 0; i < G_N_ELEMENTS(texts); i++)
	{
		g_autofree gchar *valid = texts[i].value != NULL ? g_utf8_make_valid(texts[i].value, -1) : NULL;

		if (valid == NULL)
			continue;
		json_builder_set_member_name(json, texts[i].name);
		json_builder_add_string_value(json, valid);
	}
	if (event->seconds > 0)
	{
		json_builder_set_member_name(json, "seconds");
		json_builder_add_int_value(json, event->seconds);
	}
	json_builder_end_object(json);
	root = json_builder_get_root(json);
	return json_to_string(root, FALSE);
}

/* NULL for a line that is not an event: a torn write costs one line. */
BusbarEvent *
busbar_history_from_line(
	const gchar *line
){
	g_autoptr(JsonNode) root = json_from_string(line, NULL);
	JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT(root) ? json_node_get_object(root) : NULL;
	const gchar *name;
	BusbarEvent *event;
	guint kind;

	if (object == NULL)
		return NULL;
	name = json_object_get_string_member_with_default(object, "kind", "");
	for (kind = BUSBAR_EVENT_CONNECTED; kind <= BUSBAR_EVENT_EJECTED; kind++)
		if (strcmp(name, busbar_event_kind_get_name((BusbarEventKind)kind)) == 0)
			break;
	if (kind > BUSBAR_EVENT_EJECTED)
		return NULL;
	event = busbar_event_new(json_object_get_int_member_with_default(object, "at", 0), (BusbarEventKind)kind,
	                         json_object_get_string_member_with_default(object, "device", ""),
	                         json_object_get_string_member_with_default(object, "name", "?"),
	                         json_object_get_string_member_with_default(object, "bus", NULL),
	                         json_object_get_string_member_with_default(object, "detail", NULL));
	event->seconds = (guint)CLAMP(json_object_get_int_member_with_default(object, "seconds", 0), 0, G_MAXINT);
	return event;
}

/* ── the file, on a worker ───────────────────────────────────────────── */

static gint
open_lock(
	const gchar *folder,
	const gchar *name,
	gint         how
){
	g_autofree gchar *path = g_build_filename(folder, name, NULL);
	gint fd;

	busbar_io_assert_worker("open_lock()");
	if (!busbar_io_make_folder(folder, NULL))
		return -1;
	fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (fd < 0)
		return -1;
	while (flock(fd, how) != 0)
		if (errno != EINTR)
		{
			close(fd);
			return -1;
		}
	return fd;
}

/* Becomes the recorder: a file descriptor to keep open for as long, or -1
 * when another program is. */
gint
busbar_history_try_lock(
	const gchar *folder
){
	return open_lock(folder, "recorder.lock", LOCK_EX | LOCK_NB);
}

gboolean
busbar_history_append(
	const gchar  *folder,
	GPtrArray    *events,
	GError      **error
){
	g_autofree gchar *path = g_build_filename(folder, "events.jsonl", NULL);
	g_autoptr(GString) text = g_string_new(NULL);
	gint lock;
	gint fd;
	gsize done = 0;
	guint i;

	if (events->len == 0)
		return TRUE;
	for (i = 0; i < events->len; i++)
	{
		g_autofree gchar *line = busbar_event_to_json((const BusbarEvent *)g_ptr_array_index(events, i));

		g_string_append_printf(text, "%s\n", line);
	}
	lock = open_lock(folder, "events.lock", LOCK_EX);
	fd = lock >= 0 ? open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600) : -1;
	while (fd >= 0 && done < text->len)
	{
		gssize n = write(fd, text->str + done, text->len - done);

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			break;
		done += (gsize)n;
	}
	if (done < text->len)
		g_set_error(error, G_FILE_ERROR, (gint)g_file_error_from_errno(errno), "The log %s cannot be written: %s", path, g_strerror(errno));
	if (fd >= 0)
		close(fd);
	if (lock >= 0)
		close(lock);
	return done == text->len;
}

/* The events since @since, the newest @most of them.  @tidy also takes
 * the rest out of the file, once they are worth the write. */
GPtrArray *
busbar_history_load(
	const gchar *folder,
	gint64       since,
	guint        most,
	gboolean     tidy
){
	g_autofree gchar *path = g_build_filename(folder, "events.jsonl", NULL);
	GPtrArray *events = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	g_autofree gchar *text = NULL;
	g_auto(GStrv) lines = NULL;
	gint lock = tidy ? open_lock(folder, "events.lock", LOCK_EX) : -1;
	guint dropped = 0;
	guint i;

	text = busbar_io_read(path, MAX_LOG, NULL, NULL);
	lines = g_strsplit(text != NULL ? text : "", "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		BusbarEvent *event = *lines[i] != '\0' ? busbar_history_from_line(lines[i]) : NULL;

		if (event != NULL && event->at >= since)
			g_ptr_array_add(events, event);
		else if (*lines[i] != '\0')
		{
			dropped++;
			g_clear_pointer(&event, busbar_event_free);
		}
	}
	if (events->len > most)
	{
		dropped += events->len - most;
		g_ptr_array_remove_range(events, 0, events->len - most);
	}
	if (lock >= 0 && dropped > 100)
	{
		g_autoptr(GString) kept = g_string_new(NULL);
		g_autoptr(GError) error = NULL;

		for (i = 0; i < events->len; i++)
		{
			g_autofree gchar *line = busbar_event_to_json((const BusbarEvent *)g_ptr_array_index(events, i));

			g_string_append_printf(kept, "%s\n", line);
		}
		if (!busbar_io_write(path, kept->str, (gssize)kept->len, 0600, &error))
			g_message("The log is not shortened: %s", error->message);
	}
	if (lock >= 0)
		close(lock);
	return events;
}
