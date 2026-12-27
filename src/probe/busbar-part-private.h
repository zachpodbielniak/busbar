/* busbar-part-private.h - what one collector found, and how it reads
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A collector runs on its own worker thread and fills in a BusbarPart of
 * its own.  It never sees another collector's part, so a slow one delays
 * nothing but itself.  busbar_assemble() joins the parts afterwards and
 * reads nothing.
 */

#ifndef BUSBAR_PART_PRIVATE_H
#define BUSBAR_PART_PRIVATE_H

#include "busbar.h"

G_BEGIN_DECLS

/* Where a collector reads from.  @root is "" on a real system and a
 * folder that looks like / in a test. */
typedef struct
{
	gchar        *root;
	gboolean      is_live;	/* ioctls, D-Bus and programs are allowed */
	GCancellable *cancellable;
} BusbarSource;

/* One PCI function, for the devices that sit behind it. */
typedef struct
{
	BusbarSpeed  running;
	BusbarSpeed  capable;
	gchar       *port;	/* the slot's port id, or NULL */
	gchar       *root;	/* its root port's address */
	guint        depth;	/* bridges above it */
	BusbarLanes  lanes;
} BusbarFunction;

typedef struct
{
	GPtrArray   *devices;
	GPtrArray   *ports;
	GPtrArray   *power;
	GPtrArray   *notes;
	BusbarBoard *board;
	GHashTable  *functions;	/* PCI address -> BusbarFunction */
	GHashTable  *behind;	/* device id -> the PCI address it is behind */
	GHashTable  *nets;	/* device id -> BusbarNetLink */
	GHashTable  *health;	/* block device -> BusbarHealth */
} BusbarPart;

typedef void (*BusbarCollectFunc)(
	BusbarSource *source,
	BusbarPart   *part
);

BusbarPart *
busbar_part_new(void);

void
busbar_part_free(
	BusbarPart *self
);

BusbarSnapshot *
busbar_assemble(
	GPtrArray *parts
);

/* ── reading ─────────────────────────────────────────────────────────── */

gchar *
busbar_source_read(
	BusbarSource *self,
	const gchar  *format,
	...
) G_GNUC_PRINTF(2, 3);

guint8 *
busbar_source_read_bytes(
	BusbarSource *self,
	gsize        *length,
	const gchar  *format,
	...
) G_GNUC_PRINTF(3, 4);

gint64
busbar_source_read_int(
	BusbarSource *self,
	guint         base,
	gint64        fallback,
	const gchar  *format,
	...
) G_GNUC_PRINTF(4, 5);

gboolean
busbar_source_exists(
	BusbarSource *self,
	const gchar  *format,
	...
) G_GNUC_PRINTF(2, 3);

gchar *
busbar_source_resolve(
	BusbarSource *self,
	const gchar  *format,
	...
) G_GNUC_PRINTF(2, 3);

gchar *
busbar_source_link_name(
	BusbarSource *self,
	const gchar  *format,
	...
) G_GNUC_PRINTF(2, 3);

GPtrArray *
busbar_source_list(
	BusbarSource *self,
	const gchar  *format,
	...
) G_GNUC_PRINTF(2, 3);

/* ── the collectors ──────────────────────────────────────────────────── */

void busbar_collect_usb(BusbarSource *source, BusbarPart *part);
void busbar_collect_pci(BusbarSource *source, BusbarPart *part);
void busbar_collect_storage(BusbarSource *source, BusbarPart *part);
void busbar_collect_displays(BusbarSource *source, BusbarPart *part);
void busbar_collect_network(BusbarSource *source, BusbarPart *part);
void busbar_collect_system(BusbarSource *source, BusbarPart *part);
void busbar_collect_power(BusbarSource *source, BusbarPart *part);
void busbar_collect_health(BusbarSource *source, BusbarPart *part);
void busbar_collect_bluetooth(BusbarSource *source, BusbarPart *part);

/* ── parsers, pure, for the collectors and the tests ─────────────────── */

/* A memory module, from the firmware's table or udev's copy of it. */
typedef struct
{
	gchar *slot;
	gchar *bank;
	gchar *type;
	gchar *form;
	gchar *maker;
	gchar *part;
	guint64 bytes;
	guint  rated;		/* MT/s */
	guint  configured;	/* MT/s */
} BusbarModule;

typedef struct
{
	GPtrArray   *modules;	/* BusbarModule */
	guint        slots;
	BusbarBoard *board;	/* only from the firmware's own table */
	gchar       *socket;
	guint        base_mhz;
} BusbarFirmwareTable;

void
busbar_firmware_table_free(
	BusbarFirmwareTable *self
);

BusbarFirmwareTable *
busbar_parse_smbios(
	const guint8 *data,
	gsize         length
);

BusbarFirmwareTable *
busbar_parse_udev_memory(
	const gchar *text
);

guint
busbar_parse_bos(
	const guint8 *data,
	gsize         length
);

gchar *
busbar_parse_edid_name(
	const guint8 *data,
	gsize         length
);

void
busbar_parse_iw_link(
	const gchar   *text,
	BusbarNetLink *link
);

gchar *
busbar_ids_lookup(
	const gchar *text,
	guint        vendor,
	guint        product
);

gchar *
busbar_ids_vendor(
	const gchar *text,
	guint        vendor
);

gchar *
busbar_tidy_name(
	const gchar *name
);

gchar *
busbar_clean_firmware_text(
	const gchar *text
);

gchar *
busbar_chipset_from_model(
	const gchar *model
);

gboolean
busbar_chassis_is_portable(
	guint type
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarPart, busbar_part_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarFirmwareTable, busbar_firmware_table_free)

G_END_DECLS

#endif /* BUSBAR_PART_PRIVATE_H */
