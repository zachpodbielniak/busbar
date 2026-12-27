/* busbar-event.h - one thing that happened to a device
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_EVENT_H
#define BUSBAR_EVENT_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_EVENT (busbar_event_get_type())

/**
 * BusbarEventKind:
 * @BUSBAR_EVENT_CONNECTED: a device appeared
 * @BUSBAR_EVENT_DISCONNECTED: a device went away
 * @BUSBAR_EVENT_DROPOUT: a drive went away and came back within a minute
 * @BUSBAR_EVENT_SPEED: a device's link changed speed
 * @BUSBAR_EVENT_EJECTED: the user ejected a drive
 */
typedef enum
{
	BUSBAR_EVENT_CONNECTED,
	BUSBAR_EVENT_DISCONNECTED,
	BUSBAR_EVENT_DROPOUT,
	BUSBAR_EVENT_SPEED,
	BUSBAR_EVENT_EJECTED
} BusbarEventKind;

/**
 * BusbarEvent:
 * @at: when, in Unix seconds
 * @kind: what happened
 * @device: the device's handle
 * @name: its name at the time
 * @bus: its bus, as "USB"
 * @detail: (nullable): more about it, as "gone for 4 s"
 * @seconds: for a dropout, how long the device was away
 *
 * One line of the log.  It holds no serial number and no address.
 */
struct _BusbarEvent
{
	gint64           at;
	BusbarEventKind  kind;
	gchar           *device;
	gchar           *name;
	gchar           *bus;
	gchar           *detail;
	guint            seconds;
};

GType
busbar_event_get_type(void) G_GNUC_CONST;

BusbarEvent *
busbar_event_new(
	gint64           at,
	BusbarEventKind  kind,
	const gchar     *device,
	const gchar     *name,
	const gchar     *bus,
	const gchar     *detail
);

BusbarEvent *
busbar_event_copy(
	const BusbarEvent *self
);

void
busbar_event_free(
	BusbarEvent *self
);

const gchar *
busbar_event_kind_get_name(
	BusbarEventKind kind
);

const gchar *
busbar_event_kind_get_label(
	BusbarEventKind kind
);

gchar *
busbar_event_to_json(
	const BusbarEvent *event
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarEvent, busbar_event_free)

G_END_DECLS

#endif /* BUSBAR_EVENT_H */
