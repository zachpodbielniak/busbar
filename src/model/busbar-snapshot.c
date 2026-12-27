/* busbar-snapshot.c - everything a scan saw at one moment
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#include "busbar.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(BusbarSnapshot, busbar_snapshot, busbar_snapshot_ref, busbar_snapshot_unref)

/**
 * busbar_snapshot_new:
 *
 * Returns: (transfer full): an empty snapshot, for a probe to fill in
 */
BusbarSnapshot *
busbar_snapshot_new(void)
{
	BusbarSnapshot *self;

	self = g_new0(BusbarSnapshot, 1);
	self->ref_count = 1;
	self->taken_at = g_get_real_time() / G_USEC_PER_SEC;
	self->devices = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_device_unref);
	self->ports = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_port_unref);
	self->power = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_power_free);
	self->notes = g_ptr_array_new_with_free_func(g_free);
	return self;
}

/**
 * busbar_snapshot_ref:
 * @self: a snapshot
 *
 * Returns: (transfer full): @self
 */
BusbarSnapshot *
busbar_snapshot_ref(
	BusbarSnapshot *self
){
	g_atomic_int_inc(&self->ref_count);
	return self;
}

/**
 * busbar_snapshot_unref:
 * @self: (transfer full): a snapshot
 */
void
busbar_snapshot_unref(
	BusbarSnapshot *self
){
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->host);
	g_ptr_array_unref(self->devices);
	g_ptr_array_unref(self->ports);
	g_ptr_array_unref(self->power);
	g_ptr_array_unref(self->notes);
	g_clear_pointer(&self->board, busbar_board_free);
	g_free(self);
}

/**
 * busbar_snapshot_get_device:
 * @self: a snapshot
 * @id: (nullable): a device's id or handle
 *
 * Returns: (transfer none) (nullable): the device
 */
BusbarDevice *
busbar_snapshot_get_device(
	const BusbarSnapshot *self,
	const gchar          *id
){
	guint i;

	for (i = 0; id != NULL && i < self->devices->len; i++)
	{
		BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(self->devices, i);

		if (strcmp(device->id, id) == 0 || strcmp(device->handle, id) == 0)
			return device;
	}
	return NULL;
}

/**
 * busbar_snapshot_get_port:
 * @self: a snapshot
 * @id: (nullable): a port's id
 *
 * Returns: (transfer none) (nullable): the port
 */
BusbarPort *
busbar_snapshot_get_port(
	const BusbarSnapshot *self,
	const gchar          *id
){
	guint i;

	for (i = 0; id != NULL && i < self->ports->len; i++)
	{
		BusbarPort *port = (BusbarPort *)g_ptr_array_index(self->ports, i);

		if (strcmp(port->id, id) == 0)
			return port;
	}
	return NULL;
}

/**
 * busbar_snapshot_find_device:
 * @self: a snapshot
 * @text: a handle, a name, or part of one
 * @error: return location for an error
 *
 * Finds the one device a person means.  A whole name wins over part of
 * one, and a listed device over a hidden one with the same text.
 *
 * Returns: (transfer none) (nullable): the device; %NULL with
 *   %BUSBAR_ERROR_NOT_FOUND, or %BUSBAR_ERROR_AMBIGUOUS and a message that
 *   names the candidates
 */
BusbarDevice *
busbar_snapshot_find_device(
	const BusbarSnapshot  *self,
	const gchar           *text,
	GError               **error
){
	g_autofree gchar *wanted = NULL;
	g_autoptr(GString) names = g_string_new(NULL);
	BusbarDevice *found = NULL;
	guint pass;
	guint count = 0;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);

	wanted = g_utf8_casefold(text, -1);
	g_strstrip(wanted);
	if (*wanted != '\0')
	{
		found = busbar_snapshot_get_device(self, wanted);
		if (found != NULL)
			return found;
	}

	/* 0: whole names; 1: parts of listed names; 2: parts of hidden ones */
	for (pass = 0; pass < 3 && *wanted != '\0' && count == 0; pass++)
	{
		/* nothing is in @names yet: a pass that finds anything is the last */
		for (i = 0; i < self->devices->len; i++)
		{
			BusbarDevice *device = (BusbarDevice *)g_ptr_array_index(self->devices, i);
			g_autofree gchar *name = g_utf8_casefold(device->name, -1);

			if (pass == 0 ? strcmp(name, wanted) != 0
			              : (strstr(name, wanted) == NULL || device->is_hidden != (pass == 2)))
				continue;
			found = device;
			if (++count <= 8)
				g_string_append_printf(names, "%s%s (%s)", count > 1 ? ", " : "", device->name, device->handle);
		}
	}
	if (count == 1)
		return found;
	if (count == 0)
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND, "No device matches \"%s\"", text);
	else
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_AMBIGUOUS,
		            "\"%s\" matches %u devices: %s%s", text, count, names->str, count > 8 ? ", ..." : "");
	return NULL;
}

/* ── the board ───────────────────────────────────────────────────────── */

static void
slot_free(
	gpointer data
){
	BusbarSlot *slot = (BusbarSlot *)data;

	g_free(slot->name);
	g_free(slot->root);
	g_free(slot);
}

/**
 * busbar_board_new: (skip)
 *
 * Returns: (transfer full): a board with nothing known
 */
BusbarBoard *
busbar_board_new(void)
{
	BusbarBoard *self;

	self = g_new0(BusbarBoard, 1);
	self->slots = g_ptr_array_new_with_free_func(slot_free);
	return self;
}

/**
 * busbar_board_free: (skip)
 * @self: (transfer full): a board
 */
void
busbar_board_free(
	BusbarBoard *self
){
	g_free(self->maker);
	g_free(self->model);
	g_free(self->version);
	g_free(self->product);
	g_free(self->cpu);
	g_free(self->chipset);
	g_ptr_array_unref(self->slots);
	g_free(self);
}

/**
 * busbar_board_add_slot: (skip)
 * @self: a board
 * @name: the slot's name
 *
 * Returns: (transfer none): the new slot
 */
BusbarSlot *
busbar_board_add_slot(
	BusbarBoard *self,
	const gchar *name
){
	BusbarSlot *slot;

	slot = g_new0(BusbarSlot, 1);
	slot->name = g_strdup(name);
	g_ptr_array_add(self->slots, slot);
	return slot;
}

/* ── power ───────────────────────────────────────────────────────────── */

/**
 * busbar_power_new: (skip)
 * @kind: what it is
 * @name: its name
 *
 * Returns: (transfer full): a power entry with nothing else known
 */
BusbarPower *
busbar_power_new(
	BusbarPowerKind  kind,
	const gchar     *name
){
	BusbarPower *self;

	self = g_new0(BusbarPower, 1);
	self->kind = kind;
	self->name = g_strdup(name);
	self->capacity = -1;
	self->health = -1;
	self->cycles = -1;
	self->offers = g_ptr_array_new_with_free_func(g_free);
	return self;
}

/**
 * busbar_power_free: (skip)
 * @self: (transfer full): a power entry
 */
void
busbar_power_free(
	BusbarPower *self
){
	g_free(self->name);
	g_free(self->status);
	g_free(self->data_role);
	g_free(self->power_role);
	g_free(self->mode);
	g_free(self->cable);
	g_ptr_array_unref(self->offers);
	g_free(self);
}
