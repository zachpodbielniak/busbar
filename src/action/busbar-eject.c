/* busbar-eject.c - takes a drive out of use through UDisks2
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The only thing busbar does to a device.  UDisks2 does the work and asks
 * polkit whether this user may; busbar decides what to ask for, in a pure
 * function that the tests run on invented answers.  Nothing is forced: a
 * file that is still open stops it, and the reason is passed on.
 */

#include "busbar.h"
#include "action/busbar-eject-private.h"

#include <string.h>

#define UDISKS "org.freedesktop.UDisks2"

static void
step_free(
	gpointer data
){
	BusbarEjectStep *step = (BusbarEjectStep *)data;

	g_free(step->path);
	g_free(step);
}

static void
add_step(
	GPtrArray   *steps,
	const gchar *path,
	const gchar *interface,
	const gchar *method,
	gboolean     is_last
){
	BusbarEjectStep *step = g_new0(BusbarEjectStep, 1);

	step->path = g_strdup(path);
	step->interface = interface;
	step->method = method;
	step->is_last = is_last;
	g_ptr_array_add(steps, step);
}

/* An object's interface: "a{sv}", or NULL. */
static GVariant *
get_interface(
	GVariant    *objects,
	const gchar *path,
	const gchar *interface
){
	g_autoptr(GVariant) object = NULL;
	GVariantIter iter;
	const gchar *name;
	GVariant *value;

	g_variant_iter_init(&iter, objects);
	while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &name, &value))
	{
		if (strcmp(name, path) == 0)
		{
			object = value;
			break;
		}
		g_variant_unref(value);
	}
	return object != NULL ? g_variant_lookup_value(object, interface, G_VARIANT_TYPE("a{sv}")) : NULL;
}

/* Whether the computer itself lives there. */
static gboolean
is_system_folder(
	const gchar *folder
){
	static const gchar * const folders[] = { "/", "/boot", "/boot/efi", "/usr", "/var", "/etc", "/home", "/var/home", "/sysroot", "/opt", "/srv" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(folders); i++)
		if (strcmp(folder, folders[i]) == 0)
			return TRUE;
	return FALSE;
}

/* Unmounts what is on @path; FALSE when that must not be. */
static gboolean
plan_filesystem(
	GPtrArray    *steps,
	GVariant     *objects,
	const gchar  *path,
	GError      **error
){
	g_autoptr(GVariant) files = get_interface(objects, path, UDISKS ".Filesystem");
	g_autoptr(GVariant) mounts = files != NULL ? g_variant_lookup_value(files, "MountPoints", G_VARIANT_TYPE("aay")) : NULL;
	gsize i;

	for (i = 0; mounts != NULL && i < g_variant_n_children(mounts); i++)
	{
		g_autoptr(GVariant) one = g_variant_get_child_value(mounts, i);
		const gchar *folder = g_variant_get_bytestring(one);

		if (is_system_folder(folder))
		{
			g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_REFUSED, "The computer runs from this drive: it is mounted at %s", folder);
			return FALSE;
		}
		/* one call takes one mount away */
		add_step(steps, path, UDISKS ".Filesystem", "Unmount", FALSE);
	}
	return TRUE;
}

GPtrArray *
busbar_eject_plan(
	GVariant     *objects,
	const gchar  *block,
	GError      **error
){
	g_autoptr(GPtrArray) steps = g_ptr_array_new_with_free_func(step_free);
	g_autofree gchar *file = g_strconcat("/dev/", block, NULL);
	g_autofree gchar *drive = NULL;
	g_autoptr(GVariant) facts = NULL;
	gboolean can_power_off = FALSE;
	gboolean can_eject = FALSE;
	guint pass;

	/* 0: find the drive; 1: everything on it.  A drive's partitions are
	 * blocks of their own that name the same drive. */
	for (pass = 0; pass < 2; pass++)
	{
		GVariantIter iter;
		const gchar *path;
		GVariant *interfaces;

		g_variant_iter_init(&iter, objects);
		while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces))
		{
			g_autoptr(GVariant) owned = interfaces;
			g_autoptr(GVariant) one = g_variant_lookup_value(interfaces, UDISKS ".Block", G_VARIANT_TYPE("a{sv}"));
			g_autoptr(GVariant) device = one != NULL ? g_variant_lookup_value(one, "Device", G_VARIANT_TYPE("ay")) : NULL;
			g_autoptr(GVariant) encrypted = NULL;
			const gchar *on = NULL;
			const gchar *clear = NULL;

			if (one == NULL || !g_variant_lookup(one, "Drive", "&o", &on))
				continue;
			if (pass == 0)
			{
				if (device != NULL && strcmp(g_variant_get_bytestring(device), file) == 0 && strcmp(on, "/") != 0)
				{
					g_free(drive);
					drive = g_strdup(on);
				}
				continue;
			}
			if (strcmp(on, drive) != 0)
				continue;
			if (!plan_filesystem(steps, objects, path, error))
				return NULL;
			/* an encrypted partition: what is inside it first, then it */
			encrypted = g_variant_lookup_value(interfaces, UDISKS ".Encrypted", G_VARIANT_TYPE("a{sv}"));
			if (encrypted != NULL && g_variant_lookup(encrypted, "CleartextDevice", "&o", &clear) && strcmp(clear, "/") != 0)
			{
				if (!plan_filesystem(steps, objects, clear, error))
					return NULL;
				add_step(steps, path, UDISKS ".Encrypted", "Lock", FALSE);
			}
		}
		if (drive == NULL)
		{
			g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND, "UDisks2 does not know the drive %s", file);
			return NULL;
		}
	}
	facts = get_interface(objects, drive, UDISKS ".Drive");
	if (facts != NULL)
	{
		(void)g_variant_lookup(facts, "CanPowerOff", "b", &can_power_off);
		(void)g_variant_lookup(facts, "Ejectable", "b", &can_eject);
	}
	/* a card reader stays when its card is ejected; a USB drive is turned
	 * off as a whole */
	if (can_power_off)
		add_step(steps, drive, UDISKS ".Drive", "PowerOff", TRUE);
	else if (can_eject)
		add_step(steps, drive, UDISKS ".Drive", "Eject", TRUE);
	else if (steps->len == 0)
	{
		g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_NOT_SUPPORTED,
		                    "Nothing on it is mounted and it cannot be turned off: it can be unplugged");
		return NULL;
	}
	else
		((BusbarEjectStep *)g_ptr_array_index(steps, steps->len - 1))->is_last = TRUE;
	return g_steal_pointer(&steps);
}

/* ── doing it ────────────────────────────────────────────────────────── */

typedef struct
{
	gchar           *block;
	GFunc            before_last;
	gpointer         before_last_data;
	GDBusConnection *bus;
	GPtrArray       *steps;
	guint            at;
} Eject;

static void
eject_free(
	gpointer data
){
	Eject *eject = (Eject *)data;

	g_free(eject->block);
	g_clear_object(&eject->bus);
	g_clear_pointer(&eject->steps, g_ptr_array_unref);
	g_free(eject);
}

static void next_step(GTask *task);

static void
on_step(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	Eject *eject = (Eject *)g_task_get_task_data(task);
	GError *error = NULL;
	g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);

	if (reply == NULL)
	{
		if (g_dbus_error_is_remote_error(error))
		{
			g_dbus_error_strip_remote_error(error);
			g_task_return_new_error(task, BUSBAR_ERROR, BUSBAR_ERROR_REFUSED, "%s", error->message);
			g_error_free(error);
		}
		else
			g_task_return_error(task, error);
		return;
	}
	eject->at++;
	next_step(g_steal_pointer(&task));
}

/* Takes @task. */
static void
next_step(
	GTask *task
){
	Eject *eject = (Eject *)g_task_get_task_data(task);
	const BusbarEjectStep *step;

	if (eject->at == eject->steps->len)
	{
		g_task_return_boolean(task, TRUE);
		g_object_unref(task);
		return;
	}
	step = (const BusbarEjectStep *)g_ptr_array_index(eject->steps, eject->at);
	if (step->is_last && eject->before_last != NULL)
		eject->before_last(NULL, eject->before_last_data);
	/* no deadline: writing out a slow drive's cache takes what it takes */
	g_dbus_connection_call(eject->bus, UDISKS, step->path, step->interface, step->method, g_variant_new("(a{sv})", NULL), NULL,
	                       G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION, G_MAXINT, g_task_get_cancellable(task), on_step, task);
}

static void
on_objects(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	g_autoptr(GTask) task = G_TASK(user_data);
	Eject *eject = (Eject *)g_task_get_task_data(task);
	GError *error = NULL;
	g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
	g_autoptr(GVariant) objects = NULL;

	if (reply == NULL)
	{
		g_task_return_new_error(task, BUSBAR_ERROR, BUSBAR_ERROR_NOT_SUPPORTED, "UDisks2 does not answer: %s", error->message);
		g_error_free(error);
		return;
	}
	objects = g_variant_get_child_value(reply, 0);
	eject->steps = busbar_eject_plan(objects, eject->block, &error);
	if (eject->steps == NULL)
		g_task_return_error(task, error);
	else
		next_step(g_steal_pointer(&task));
}

static void
on_bus(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	GTask *task = G_TASK(user_data);
	Eject *eject = (Eject *)g_task_get_task_data(task);
	GError *error = NULL;

	(void)source;
	eject->bus = g_bus_get_finish(result, &error);
	if (eject->bus == NULL)
	{
		g_task_return_error(task, error);
		g_object_unref(task);
		return;
	}
	g_dbus_connection_call(eject->bus, UDISKS, "/org/freedesktop/UDisks2", "org.freedesktop.DBus.ObjectManager",
	                       "GetManagedObjects", NULL, G_VARIANT_TYPE("(a{oa{sa{sv}}})"), G_DBUS_CALL_FLAGS_NONE, 10000,
	                       g_task_get_cancellable(task), on_objects, task);
}

void
busbar_eject_async(
	const gchar         *block,
	GFunc                before_last,
	gpointer             before_last_data,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	GTask *task = g_task_new(NULL, cancellable, callback, user_data);
	Eject *eject = g_new0(Eject, 1);

	g_task_set_source_tag(task, busbar_eject_async);
	eject->block = g_strdup(block);
	eject->before_last = before_last;
	eject->before_last_data = before_last_data;
	g_task_set_task_data(task, eject, eject_free);
	g_bus_get(G_BUS_TYPE_SYSTEM, cancellable, on_bus, task);
}

gboolean
busbar_eject_finish(
	GAsyncResult  *result,
	GError       **error
){
	return g_task_propagate_boolean(G_TASK(result), error);
}
