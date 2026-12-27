/* busbar-event.c - one thing that happened to a device
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"

G_DEFINE_BOXED_TYPE(BusbarEvent, busbar_event, busbar_event_copy, busbar_event_free)

/* The name is what the log file holds, so it never changes. */
static const gchar * const kinds[][2] =
{
	{ "connected", "Connected" },
	{ "disconnected", "Disconnected" },
	{ "dropout", "Dropped out" },
	{ "speed", "Speed changed" },
	{ "ejected", "Ejected" }
};

/**
 * busbar_event_new:
 * @at: when, in Unix seconds
 * @kind: what happened
 * @device: the device's handle
 * @name: its name
 * @bus: (nullable): its bus
 * @detail: (nullable): more about it
 *
 * Returns: (transfer full): an event
 */
BusbarEvent *
busbar_event_new(
	gint64           at,
	BusbarEventKind  kind,
	const gchar     *device,
	const gchar     *name,
	const gchar     *bus,
	const gchar     *detail
){
	BusbarEvent *self;

	self = g_new0(BusbarEvent, 1);
	self->at = at;
	self->kind = kind;
	self->device = g_strdup(device);
	self->name = g_strdup(name);
	self->bus = g_strdup(bus);
	self->detail = g_strdup(detail);
	return self;
}

/**
 * busbar_event_copy:
 * @self: an event
 *
 * Returns: (transfer full): a copy
 */
BusbarEvent *
busbar_event_copy(
	const BusbarEvent *self
){
	BusbarEvent *copy;

	copy = busbar_event_new(self->at, self->kind, self->device, self->name, self->bus, self->detail);
	copy->seconds = self->seconds;
	return copy;
}

/**
 * busbar_event_free:
 * @self: (transfer full): an event
 */
void
busbar_event_free(
	BusbarEvent *self
){
	g_free(self->device);
	g_free(self->name);
	g_free(self->bus);
	g_free(self->detail);
	g_free(self);
}

/**
 * busbar_event_kind_get_name:
 * @kind: a kind of event
 *
 * Returns: (transfer none): its name in files and data
 */
const gchar *
busbar_event_kind_get_name(
	BusbarEventKind kind
){
	return (guint)kind < G_N_ELEMENTS(kinds) ? kinds[kind][0] : NULL;
}

/**
 * busbar_event_kind_get_label:
 * @kind: a kind of event
 *
 * Returns: (transfer none): its name for people
 */
const gchar *
busbar_event_kind_get_label(
	BusbarEventKind kind
){
	return (guint)kind < G_N_ELEMENTS(kinds) ? kinds[kind][1] : NULL;
}
