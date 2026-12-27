/* busbar-monitor.c - says when the hardware changed
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Listens to udev on a netlink socket and to BlueZ on the system bus.
 * Both only ever hand over what has already arrived, so this lives on the
 * main thread.  What changed does not matter: the answer is always a new
 * scan, on workers.
 */

#include "probe/busbar-monitor-private.h"

#include <errno.h>
#include <glib-unix.h>
#include <linux/netlink.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* One plug makes dozens of messages: wait until they stop. */
#define SETTLE_MS 300
/* A battery says something every few seconds. */
#define POWER_MS  5000

/* udev's own messages, sent once it is done with a device; the kernel's
 * (group 1) come too early for the udev database. */
#define UDEV_GROUP 2

struct _BusbarMonitor
{
	BusbarMonitorFunc  callback;
	gpointer           user_data;
	GMainContext      *context;
	gint               fd;
	GSource           *source;
	GSource           *timer;
	gint64             due;		/* when the timer fires */
	GCancellable      *cancellable;
	GDBusConnection   *bus;
	guint              bluez;
};

static gboolean
on_settled(
	gpointer user_data
){
	BusbarMonitor *self = (BusbarMonitor *)user_data;

	g_clear_pointer(&self->timer, g_source_unref);
	self->callback(self->user_data);
	return G_SOURCE_REMOVE;
}

static void
plan(
	BusbarMonitor *self,
	guint          delay
){
	gint64 due = g_get_monotonic_time() + (gint64)delay * 1000;

	if (self->timer != NULL)
	{
		/* something slow never puts off something quick */
		if (delay > SETTLE_MS && self->due < due)
			return;
		g_source_destroy(self->timer);
		g_clear_pointer(&self->timer, g_source_unref);
	}
	self->due = due;
	self->timer = g_timeout_source_new(delay);
	g_source_set_callback(self->timer, on_settled, self, NULL);
	g_source_attach(self->timer, self->context);
}

guint
busbar_monitor_judge(
	const gchar *message,
	gsize        length
){
	static const gchar * const wanted[] =
	{
		"usb", "pci", "block", "nvme", "net", "drm", "typec", "usb_power_delivery", "bluetooth", "sound", "mmc", "thunderbolt"
	};
	const gchar *end = message + length;
	const gchar *p = message;

	/* the properties come after a header, each ended by a zero byte */
	while (p < end)
	{
		gsize n = strnlen(p, (gsize)(end - p));
		const gchar *mark = g_strstr_len(p, (gssize)n, "SUBSYSTEM=");
		guint i;

		if (mark != NULL)
		{
			mark += strlen("SUBSYSTEM=");
			if (strcmp(mark, "power_supply") == 0)
				return POWER_MS;
			for (i = 0; i < G_N_ELEMENTS(wanted); i++)
				if (strcmp(mark, wanted[i]) == 0)
					return SETTLE_MS;
			return 0;
		}
		p += n + 1;
	}
	return 0;
}

static gboolean
on_message(
	gint         fd,
	GIOCondition condition,
	gpointer     user_data
){
	BusbarMonitor *self = (BusbarMonitor *)user_data;
	gchar buffer[16384];
	guint count;

	(void)condition;
	/* a storm is taken in slices, so the main loop keeps turning */
	for (count = 0; count < 64; count++)
	{
		struct sockaddr_nl from;
		socklen_t size = sizeof from;
		gssize n = recvfrom(fd, buffer, sizeof buffer - 1, MSG_DONTWAIT, (struct sockaddr *)&from, &size);
		guint delay;

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && errno == ENOBUFS)
		{
			plan(self, SETTLE_MS);	/* some were lost: look */
			continue;
		}
		if (n < 0)
		{
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				break;
			g_message("Changes are no longer announced: %s", g_strerror(errno));
			g_clear_pointer(&self->source, g_source_unref);
			return G_SOURCE_REMOVE;
		}
		buffer[n] = '\0';
		delay = busbar_monitor_judge(buffer, (gsize)n);
		if (delay > 0)
			plan(self, delay);
	}
	return G_SOURCE_CONTINUE;
}

static void
listen_to_udev(
	BusbarMonitor *self
){
	struct sockaddr_nl address;

	self->fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_KOBJECT_UEVENT);
	memset(&address, 0, sizeof address);
	address.nl_family = AF_NETLINK;
	address.nl_groups = UDEV_GROUP;
	if (self->fd < 0 || bind(self->fd, (struct sockaddr *)&address, sizeof address) != 0)
	{
		g_message("Changes are not announced here: %s", g_strerror(errno));
		return;
	}
	self->source = g_unix_fd_source_new(self->fd, G_IO_IN);
	g_source_set_callback(self->source, G_SOURCE_FUNC(on_message), self, NULL);
	g_source_attach(self->source, self->context);
}

static void
on_bluez(
	GDBusConnection *bus,
	const gchar     *sender,
	const gchar     *path,
	const gchar     *interface,
	const gchar     *signal_name,
	GVariant        *parameters,
	gpointer         user_data
){
	g_autoptr(GVariant) changed = NULL;
	g_autoptr(GVariant) connected = NULL;

	(void)bus;
	(void)sender;
	(void)path;
	(void)interface;
	(void)signal_name;
	if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(sa{sv}as)")))
		return;
	changed = g_variant_get_child_value(parameters, 1);
	connected = g_variant_lookup_value(changed, "Connected", G_VARIANT_TYPE_BOOLEAN);
	if (connected != NULL)
		plan((BusbarMonitor *)user_data, SETTLE_MS);
}

static void
on_bus(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GError) error = NULL;
	GDBusConnection *bus = g_bus_get_finish(result, &error);
	BusbarMonitor *self;

	(void)source;
	/* cancelled means freed: @user_data is not to be touched */
	if (bus == NULL)
	{
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			g_debug("Bluetooth changes are not announced: %s", error->message);
		return;
	}
	self = (BusbarMonitor *)user_data;
	self->bus = bus;
	self->bluez = g_dbus_connection_signal_subscribe(bus, "org.bluez", "org.freedesktop.DBus.Properties", "PropertiesChanged",
	                                                 NULL, "org.bluez.Device1", G_DBUS_SIGNAL_FLAGS_NONE, on_bluez, self, NULL);
}

/* @callback runs on the caller's main context, a moment after the last of
 * a burst of changes. */
BusbarMonitor *
busbar_monitor_new(
	BusbarMonitorFunc callback,
	gpointer          user_data
){
	BusbarMonitor *self = g_new0(BusbarMonitor, 1);

	self->callback = callback;
	self->user_data = user_data;
	self->context = g_main_context_ref_thread_default();
	self->cancellable = g_cancellable_new();
	listen_to_udev(self);
	g_bus_get(G_BUS_TYPE_SYSTEM, self->cancellable, on_bus, self);
	return self;
}

void
busbar_monitor_free(
	BusbarMonitor *self
){
	g_cancellable_cancel(self->cancellable);
	g_object_unref(self->cancellable);
	if (self->bus != NULL)
		g_dbus_connection_signal_unsubscribe(self->bus, self->bluez);
	g_clear_object(&self->bus);
	if (self->source != NULL)
		g_source_destroy(self->source);
	g_clear_pointer(&self->source, g_source_unref);
	if (self->timer != NULL)
		g_source_destroy(self->timer);
	g_clear_pointer(&self->timer, g_source_unref);
	if (self->fd >= 0)
		close(self->fd);
	g_main_context_unref(self->context);
	g_free(self);
}
