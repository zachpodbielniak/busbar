/* busbar-bluetooth.c - Bluetooth radios and devices, from BlueZ
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "probe/busbar-part-private.h"

#include <stdio.h>
#include <string.h>

/* BlueZ names an icon for each kind of device. */
static BusbarKind
bluetooth_kind(
	const gchar *icon,
	const gchar *name
){
	static const struct { const gchar *icon; BusbarKind kind; } icons[] =
	{
		{ "input-mouse", BUSBAR_KIND_MOUSE }, { "input-keyboard", BUSBAR_KIND_KEYBOARD },
		{ "input-gaming", BUSBAR_KIND_GAMEPAD }, { "input-tablet", BUSBAR_KIND_PEN },
		{ "audio-headset", BUSBAR_KIND_HEADPHONES }, { "audio-headphones", BUSBAR_KIND_HEADPHONES },
		{ "audio-card", BUSBAR_KIND_SPEAKER }, { "audio-input-microphone", BUSBAR_KIND_MICROPHONE },
		{ "phone", BUSBAR_KIND_PHONE }, { "computer", BUSBAR_KIND_OTHER }, { "printer", BUSBAR_KIND_PRINTER },
		{ "camera-photo", BUSBAR_KIND_CAMERA }, { "camera-video", BUSBAR_KIND_CAMERA },
		{ "network-wireless", BUSBAR_KIND_NETWORK }
	};
	g_autofree gchar *low = g_utf8_strdown(name, -1);
	guint i;

	for (i = 0; icon != NULL && i < G_N_ELEMENTS(icons); i++)
		if (strcmp(icon, icons[i].icon) == 0)
			return icons[i].kind;
	if (strstr(low, "bud") != NULL || strstr(low, "airpod") != NULL || strstr(low, "headphone") != NULL)
		return BUSBAR_KIND_HEADPHONES;
	return BUSBAR_KIND_OTHER;
}

static void
add_adapter(
	BusbarPart  *part,
	const gchar *path,
	GVariant    *adapter
){
	const gchar *hci = strrchr(path, '/') + 1;
	g_autofree gchar *id = g_strconcat("bt:", hci, NULL);
	g_autoptr(BusbarPort) port = busbar_port_new(id, "Bluetooth radio", BUSBAR_PORT_BLUETOOTH, BUSBAR_BUS_BLUETOOTH);
	gboolean powered = FALSE;

	g_variant_lookup(adapter, "Powered", "b", &powered);
	port->spec = g_strdup(powered ? "On" : "Off");
	port->placement = BUSBAR_PLACEMENT_INTERNAL;
	g_ptr_array_add(part->ports, g_steal_pointer(&port));
}

static void
add_device(
	BusbarPart  *part,
	GVariant    *properties,
	GVariant    *battery
){
	g_autoptr(BusbarDevice) device = NULL;
	g_autofree gchar *id = NULL;
	const gchar *address = NULL;
	const gchar *name = NULL;
	const gchar *icon = NULL;
	const gchar *adapter = NULL;
	const gchar *modalias = NULL;
	gboolean connected = FALSE;
	gboolean paired = FALSE;
	guint8 percent = 0;

	g_variant_lookup(properties, "Connected", "b", &connected);
	g_variant_lookup(properties, "Paired", "b", &paired);
	/* a scan by some other program leaves strangers in this list */
	if ((!connected && !paired) || !g_variant_lookup(properties, "Address", "&s", &address))
		return;
	g_variant_lookup(properties, "Icon", "&s", &icon);
	if (!g_variant_lookup(properties, "Alias", "&s", &name) || *name == '\0')
		name = "Bluetooth device";
	/* a device without a name is called by its address, which is private */
	if (strlen(name) == 17 && (name[2] == '-' || name[2] == ':') && (name[5] == '-' || name[5] == ':'))
		name = "Bluetooth device";
	id = g_strconcat("bt:", address, NULL);
	device = busbar_device_new(id, name, bluetooth_kind(icon, name), BUSBAR_BUS_BLUETOOTH);
	device->is_connected = connected;
	if (g_variant_lookup(properties, "Adapter", "&o", &adapter) && strrchr(adapter, '/') != NULL)
		device->port = g_strconcat("bt:", strrchr(adapter, '/') + 1, NULL);
	/* "usb:v046DpB01Dd0025" */
	if (g_variant_lookup(properties, "Modalias", "&s", &modalias) && strchr(modalias, 'v') != NULL)
		if (sscanf(strchr(modalias, ':') != NULL ? strchr(modalias, ':') : "", ":v%4xp%4x",
		           &device->vendor_id, &device->product_id) != 2)
			device->vendor_id = device->product_id = 0;
	if (battery != NULL && g_variant_lookup(battery, "Percentage", "y", &percent))
		device->battery = MIN(percent, 100);
	busbar_device_add_fact(device, "Paired", paired ? "Yes" : "No", FALSE);
	busbar_device_add_fact(device, "Address", address, TRUE);
	g_ptr_array_add(part->devices, g_steal_pointer(&device));
}

void
busbar_collect_bluetooth(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GDBusConnection) bus = NULL;
	g_autoptr(GVariant) reply = NULL;
	g_autoptr(GVariant) objects = NULL;
	g_autoptr(GPtrArray) radios = busbar_source_list(source, "/sys/class/bluetooth");
	GVariantIter iter;
	const gchar *path;
	GVariant *interfaces;

	/* without a radio there is nobody to ask, and nothing to be sorry for */
	if (!source->is_live || radios->len == 0)
		return;
	bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, source->cancellable, NULL);
	if (bus != NULL)
		reply = g_dbus_connection_call_sync(bus, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
		                                    "GetManagedObjects", NULL, G_VARIANT_TYPE("(a{oa{sa{sv}}})"),
		                                    G_DBUS_CALL_FLAGS_NONE, 4000, source->cancellable, NULL);
	if (reply == NULL)
	{
		g_ptr_array_add(part->notes, g_strdup("Bluetooth devices are not shown: BlueZ did not answer."));
		return;
	}
	objects = g_variant_get_child_value(reply, 0);
	g_variant_iter_init(&iter, objects);
	while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces))
	{
		g_autoptr(GVariant) owned = interfaces;
		g_autoptr(GVariant) adapter = g_variant_lookup_value(owned, "org.bluez.Adapter1", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) device = g_variant_lookup_value(owned, "org.bluez.Device1", G_VARIANT_TYPE_VARDICT);
		g_autoptr(GVariant) battery = g_variant_lookup_value(owned, "org.bluez.Battery1", G_VARIANT_TYPE_VARDICT);

		if (adapter != NULL)
			add_adapter(part, path, adapter);
		if (device != NULL)
			add_device(part, device, battery);
	}
}
