/* busbar-displays.c - displays from sysfs, and their refresh rates from DRM
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 *
 * The rates come from the kernel itself, so they are right under any
 * compositor.  The "current" call returns what the kernel already knows;
 * the other one would probe the cable again and can blank a screen.
 */

#include "probe/busbar-part-private.h"

#include <string.h>

#ifdef BUSBAR_HAVE_DRM
#include <fcntl.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

/* The mode a connector shows now and the best refresh rate it has at
 * that resolution. */
static gboolean
read_rates(
	const gchar *card,
	guint32      connector_id,
	guint       *now,
	guint       *best
){
	g_autofree gchar *path = g_strconcat("/dev/dri/", card, NULL);
	drmModeConnector *connector;
	drmModeEncoder *encoder = NULL;
	drmModeCrtc *crtc = NULL;
	gint fd;
	gint i;

	fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
	if (fd < 0)
		return FALSE;
	/* the first program to open a card with no compositor running becomes
	 * its master, and would keep one from starting */
	if (drmIsMaster(fd))
		drmDropMaster(fd);
	connector = drmModeGetConnectorCurrent(fd, connector_id);
	if (connector != NULL && connector->encoder_id != 0)
		encoder = drmModeGetEncoder(fd, connector->encoder_id);
	if (encoder != NULL && encoder->crtc_id != 0)
		crtc = drmModeGetCrtc(fd, encoder->crtc_id);
	*now = 0;
	*best = 0;
	if (crtc != NULL && crtc->mode_valid)
	{
		*now = crtc->mode.vrefresh;
		*best = *now;
		for (i = 0; i < connector->count_modes; i++)
		{
			const drmModeModeInfo *mode = &connector->modes[i];

			if (mode->hdisplay == crtc->mode.hdisplay && mode->vdisplay == crtc->mode.vdisplay &&
			    (mode->flags & DRM_MODE_FLAG_INTERLACE) == 0)
				*best = MAX(*best, mode->vrefresh);
		}
		/* 59 and 60 are both 59.94 Hz */
		if (*best <= *now + 1)
			*best = *now;
	}
	if (crtc != NULL)
		drmModeFreeCrtc(crtc);
	if (encoder != NULL)
		drmModeFreeEncoder(encoder);
	if (connector != NULL)
		drmModeFreeConnector(connector);
	close(fd);
	return *now > 0;
}
#endif

static const gchar *
output_label(
	const gchar *connector
){
	static const gchar * const labels[][2] =
	{
		{ "eDP", "Built-in" }, { "LVDS", "Built-in" }, { "DSI", "Built-in" }, { "DP", "DisplayPort" },
		{ "HDMI", "HDMI" }, { "DVI", "DVI" }, { "VGA", "VGA" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(labels); i++)
		if (g_str_has_prefix(connector, labels[i][0]))
			return labels[i][1];
	return "Display output";
}

void
busbar_collect_displays(
	BusbarSource *source,
	BusbarPart   *part
){
	g_autoptr(GPtrArray) names = busbar_source_list(source, "/sys/class/drm");
	guint i;

	for (i = 0; i < names->len; i++)
	{
		const gchar *name = (const gchar *)g_ptr_array_index(names, i);
		const gchar *connector = strchr(name, '-');
		g_autoptr(BusbarDevice) device = NULL;
		g_autofree gchar *card = NULL;
		g_autofree gchar *status = NULL;
		g_autofree gchar *enabled = NULL;
		g_autofree gchar *title = NULL;
		g_autofree gchar *modes = NULL;
		g_autofree gchar *id = NULL;
		g_autofree gchar *gpu = NULL;
		g_autofree guint8 *edid = NULL;
		const gchar *kind;
		gsize length = 0;
		gint64 connector_id;

		if (!g_str_has_prefix(name, "card") || connector == NULL)
			continue;
		connector++;
		status = busbar_source_read(source, "/sys/class/drm/%s/status", name);
		if (g_strcmp0(status, "connected") != 0)
			continue;
		card = g_strndup(name, (gsize)(connector - name - 1));
		kind = output_label(connector);
		edid = busbar_source_read_bytes(source, &length, "/sys/class/drm/%s/edid", name);
		title = edid != NULL ? busbar_parse_edid_name(edid, length) : NULL;
		if (title == NULL)
			title = g_strdup(strcmp(kind, "Built-in") == 0 ? "Built-in display" : "Display");
		id = g_strconcat("drm:", name, NULL);
		device = busbar_device_new(id, title, BUSBAR_KIND_MONITOR, BUSBAR_BUS_DISPLAY);
		g_free(device->bus_label);
		device->bus_label = g_strdup(kind);
		device->driver = NULL;
		if (strcmp(kind, "Built-in") == 0)
			device->placement = BUSBAR_PLACEMENT_INTERNAL;
		busbar_device_add_fact(device, "Output", connector, FALSE);
		modes = busbar_source_read(source, "/sys/class/drm/%s/modes", name);
		if (modes != NULL)
			modes[strcspn(modes, "\n")] = '\0';
		busbar_device_add_fact(device, "Best resolution", modes, FALSE);
		enabled = busbar_source_read(source, "/sys/class/drm/%s/enabled", name);
		busbar_device_add_fact(device, "State", g_strcmp0(enabled, "disabled") == 0 ? "Off" : NULL, FALSE);

		/* the graphics card it is plugged into: its outputs are the port */
		gpu = busbar_source_link_name(source, "/sys/class/drm/%s/device", card);
		if (gpu != NULL)
		{
			guint k;
			gboolean known = FALSE;

			device->port = g_strconcat("gpu:", gpu, NULL);
			g_hash_table_insert(part->behind, g_strdup(id), g_strdup(gpu));
			for (k = 0; k < part->ports->len; k++)
				known |= strcmp(((BusbarPort *)g_ptr_array_index(part->ports, k))->id, device->port) == 0;
			if (!known)
				g_ptr_array_add(part->ports, busbar_port_new(device->port, "Display outputs", BUSBAR_PORT_DISPLAY,
				                                             BUSBAR_BUS_DISPLAY));
		}
		connector_id = busbar_source_read_int(source, 10, 0, "/sys/class/drm/%s/connector_id", name);
#ifdef BUSBAR_HAVE_DRM
		if (source->is_live && connector_id > 0)
		{
			guint now = 0;
			guint best = 0;

			if (read_rates(card, (guint32)connector_id, &now, &best))
			{
				busbar_speed_set(&device->running, BUSBAR_SPEED_REFRESH, now, 0);
				busbar_speed_set(&device->capable, BUSBAR_SPEED_REFRESH, best, 0);
				if (now < best)
					device->limit = BUSBAR_LIMIT_UNKNOWN;
			}
		}
#else
		(void)connector_id;
#endif
		g_ptr_array_add(part->devices, g_steal_pointer(&device));
	}
}
