/* busbar-action.c - what a person can do, in every client
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"

static const struct
{
	const gchar *name;
	const gchar *label;
	gboolean     needs_device;
} actions[BUSBAR_N_ACTIONS] =
{
	{ "scan", "Scan again", FALSE },
	{ "eject", "Eject safely", TRUE },
	{ "name", "Rename", TRUE },
	{ "place", "Set where it is", TRUE },
	{ "search", "Search online", TRUE },
	{ "report", "Export a report", FALSE },
	{ "themes", "Change the theme", FALSE },
	{ "config", "Settings", FALSE }
};

/**
 * busbar_action_get_name:
 * @action: an action
 *
 * Returns: (transfer none): its name, which is the CLI's command for it
 */
const gchar *
busbar_action_get_name(
	BusbarAction action
){
	g_return_val_if_fail((guint)action < BUSBAR_N_ACTIONS, NULL);

	return actions[action].name;
}

/**
 * busbar_action_get_label:
 * @action: an action
 *
 * Returns: (transfer none): its name for people
 */
const gchar *
busbar_action_get_label(
	BusbarAction action
){
	g_return_val_if_fail((guint)action < BUSBAR_N_ACTIONS, NULL);

	return actions[action].label;
}

/**
 * busbar_action_needs_device:
 * @action: an action
 *
 * Returns: whether it is done to a device
 */
gboolean
busbar_action_needs_device(
	BusbarAction action
){
	g_return_val_if_fail((guint)action < BUSBAR_N_ACTIONS, FALSE);

	return actions[action].needs_device;
}
