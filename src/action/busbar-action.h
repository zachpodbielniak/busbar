/* busbar-action.h - what a person can do, in every client
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_ACTION_H
#define BUSBAR_ACTION_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>

G_BEGIN_DECLS

/**
 * BusbarAction:
 * @BUSBAR_ACTION_SCAN: look again
 * @BUSBAR_ACTION_EJECT: eject a drive
 * @BUSBAR_ACTION_RENAME: give a device a name of one's own
 * @BUSBAR_ACTION_PLACE: say where a device's port is
 * @BUSBAR_ACTION_SEARCH: search the web for a device
 * @BUSBAR_ACTION_EXPORT: write a report
 * @BUSBAR_ACTION_THEME: change the colours
 * @BUSBAR_ACTION_CONFIGURE: change a setting
 * @BUSBAR_N_ACTIONS: how many there are
 *
 * Like the pages, this list keeps the clients alike: each offers all of
 * them, and the tests fail when one does not.
 */
typedef enum
{
	BUSBAR_ACTION_SCAN,
	BUSBAR_ACTION_EJECT,
	BUSBAR_ACTION_RENAME,
	BUSBAR_ACTION_PLACE,
	BUSBAR_ACTION_SEARCH,
	BUSBAR_ACTION_EXPORT,
	BUSBAR_ACTION_THEME,
	BUSBAR_ACTION_CONFIGURE,
	BUSBAR_N_ACTIONS
} BusbarAction;

const gchar *
busbar_action_get_name(
	BusbarAction action
);

const gchar *
busbar_action_get_label(
	BusbarAction action
);

gboolean
busbar_action_needs_device(
	BusbarAction action
);

G_END_DECLS

#endif /* BUSBAR_ACTION_H */
