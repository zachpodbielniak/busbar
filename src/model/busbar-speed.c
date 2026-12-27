/* busbar-speed.c - link speeds, in the units each bus uses
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#include "busbar.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(BusbarSpeed, busbar_speed, busbar_speed_copy, busbar_speed_free)

/**
 * busbar_speed_copy:
 * @self: a speed
 *
 * Returns: (transfer full): a copy
 */
BusbarSpeed *
busbar_speed_copy(
	const BusbarSpeed *self
){
	return (BusbarSpeed *)g_memdup2(self, sizeof *self);
}

/**
 * busbar_speed_free:
 * @self: (transfer full): a speed from busbar_speed_copy()
 */
void
busbar_speed_free(
	BusbarSpeed *self
){
	g_free(self);
}

/**
 * busbar_speed_set:
 * @self: a speed
 * @kind: its bus
 * @value: the speed in that bus's unit; 0 makes it unknown
 * @width: lanes, for PCIe
 */
void
busbar_speed_set(
	BusbarSpeed     *self,
	BusbarSpeedKind  kind,
	guint            value,
	guint            width
){
	self->kind = value > 0 ? kind : BUSBAR_SPEED_NONE;
	self->value = value;
	self->width = kind == BUSBAR_SPEED_PCIE ? width : 0;
}

/**
 * busbar_speed_is_known:
 * @self: a speed
 *
 * Returns: whether the system reported it
 */
gboolean
busbar_speed_is_known(
	const BusbarSpeed *self
){
	return self->kind != BUSBAR_SPEED_NONE;
}

/**
 * busbar_speed_equal:
 * @a: a speed
 * @b: another
 *
 * Returns: whether they are the same
 */
gboolean
busbar_speed_equal(
	const BusbarSpeed *a,
	const BusbarSpeed *b
){
	return a->kind == b->kind && a->value == b->value && a->width == b->width;
}

/**
 * busbar_speed_get_mbps:
 * @self: a speed
 *
 * Usable bandwidth, to compare two speeds of one bus: a PCIe link counts
 * every lane after line coding.  A refresh rate is no bandwidth and comes
 * back as its hertz.
 *
 * Returns: megabits per second, 0 when unknown
 */
guint64
busbar_speed_get_mbps(
	const BusbarSpeed *self
){
	/* per lane, after 8b/10b (1 and 2), 128b/130b (3 to 5) and FLIT (6) */
	static const guint per_lane[] = { 0, 2000, 4000, 7877, 15754, 31508, 60500 };
	static const guint sata[] = { 0, 1500, 3000, 6000 };

	switch (self->kind)
	{
	case BUSBAR_SPEED_PCIE:
		return self->value < G_N_ELEMENTS(per_lane) ? (guint64)per_lane[self->value] * self->width : 0;
	case BUSBAR_SPEED_SATA:
		return self->value < G_N_ELEMENTS(sata) ? sata[self->value] : 0;
	case BUSBAR_SPEED_MEMORY:
		return (guint64)self->value * 64;	/* one 64-bit channel */
	case BUSBAR_SPEED_USB:
	case BUSBAR_SPEED_REFRESH:
	case BUSBAR_SPEED_NETWORK:
		return self->value;
	case BUSBAR_SPEED_NONE:
	default:
		return 0;
	}
}

/**
 * busbar_format_mbps:
 * @mbps: megabits per second
 *
 * Returns: (transfer full): as "480 Mbps", "2.5 Gbps"
 */
gchar *
busbar_format_mbps(
	guint64 mbps
){
	if (mbps < 1000)
		return g_strdup_printf("%" G_GUINT64_FORMAT " Mbps", mbps);
	if (mbps % 1000 == 0)
		return g_strdup_printf("%" G_GUINT64_FORMAT " Gbps", mbps / 1000);
	return g_strdup_printf("%.1f Gbps", (gdouble)mbps / 1000.0);
}

/**
 * busbar_speed_to_string:
 * @self: a speed
 *
 * Returns: (transfer full) (nullable): a short label, as "10 Gbps",
 *   "PCIe 4.0 x4", "165 Hz"; %NULL when unknown
 */
gchar *
busbar_speed_to_string(
	const BusbarSpeed *self
){
	switch (self->kind)
	{
	case BUSBAR_SPEED_USB:
		return self->value == 1 ? g_strdup("1.5 Mbps") : busbar_format_mbps(self->value);
	case BUSBAR_SPEED_NETWORK:
		return busbar_format_mbps(self->value);
	case BUSBAR_SPEED_PCIE:
		return g_strdup_printf("PCIe %u.0 x%u", self->value, self->width);
	case BUSBAR_SPEED_SATA:
		return g_strdup(self->value == 1 ? "1.5 Gb/s" : self->value == 2 ? "3 Gb/s" : "6 Gb/s");
	case BUSBAR_SPEED_MEMORY:
		return g_strdup_printf("%u MT/s", self->value);
	case BUSBAR_SPEED_REFRESH:
		return g_strdup_printf("%u Hz", self->value);
	case BUSBAR_SPEED_NONE:
	default:
		return NULL;
	}
}

/**
 * busbar_speed_get_standard:
 * @self: a speed
 *
 * Returns: (transfer full) (nullable): the standard behind it, as
 *   "USB 3.2 Gen 2", "16 GT/s per lane"; %NULL when unknown
 */
gchar *
busbar_speed_get_standard(
	const BusbarSpeed *self
){
	static const gchar * const gts[] = { "?", "2.5", "5", "8", "16", "32", "64" };
	static const gchar * const sata[] = { "SATA", "SATA I", "SATA II", "SATA III" };

	switch (self->kind)
	{
	case BUSBAR_SPEED_USB:
		if (self->value <= 1)
			return g_strdup("USB 1.1 Low Speed");
		if (self->value <= 12)
			return g_strdup("USB 1.1 Full Speed");
		if (self->value <= 480)
			return g_strdup("USB 2.0");
		if (self->value <= 5000)
			return g_strdup("USB 3.2 Gen 1");
		if (self->value <= 10000)
			return g_strdup("USB 3.2 Gen 2");
		if (self->value <= 20000)
			return g_strdup("USB 3.2 Gen 2x2");
		return g_strdup("USB4");
	case BUSBAR_SPEED_PCIE:
		return g_strdup_printf("%s GT/s per lane", gts[MIN(self->value, G_N_ELEMENTS(gts) - 1)]);
	case BUSBAR_SPEED_SATA:
		return g_strdup(sata[MIN(self->value, G_N_ELEMENTS(sata) - 1)]);
	case BUSBAR_SPEED_MEMORY:
		return g_strdup_printf("%u MHz memory clock", self->value / 2);
	case BUSBAR_SPEED_REFRESH:
		return g_strdup_printf("%u refreshes a second", self->value);
	case BUSBAR_SPEED_NETWORK:
	case BUSBAR_SPEED_NONE:
	default:
		return NULL;
	}
}

/**
 * busbar_speed_compare_string:
 * @running: what a link runs at
 * @capable: what it could do
 *
 * Returns: (transfer full): as "5 of 10 Gbps" or "PCIe 3.0 x4 instead of
 *   PCIe 4.0 x4"
 */
gchar *
busbar_speed_compare_string(
	const BusbarSpeed *running,
	const BusbarSpeed *capable
){
	g_autofree gchar *a = busbar_speed_to_string(running);
	g_autofree gchar *b = busbar_speed_to_string(capable);

	if (running->kind == BUSBAR_SPEED_PCIE)
		return g_strdup_printf("%s instead of %s", a, b);
	/* one unit is enough when both have it */
	if (a != NULL && b != NULL)
	{
		const gchar *unit_a = strchr(a, ' ');
		const gchar *unit_b = strchr(b, ' ');

		if (unit_a != NULL && g_strcmp0(unit_a, unit_b) == 0)
			return g_strdup_printf("%.*s of %s", (gint)(unit_a - a), a, b);
	}
	return g_strdup_printf("%s of %s", a, b);
}
