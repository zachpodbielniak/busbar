/* busbar-page.h - the pages every client has, and what they are made of
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This is the list that keeps the clients alike.  A client shows every
 * page in it, and the tests fail if one is left out.
 */

#ifndef BUSBAR_PAGE_H
#define BUSBAR_PAGE_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"
#include "document/busbar-document.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_STATE (busbar_state_get_type())

/**
 * BusbarPage:
 * @BUSBAR_PAGE_SUMMARY: counts and issues
 * @BUSBAR_PAGE_DEVICES: every device
 * @BUSBAR_PAGE_TREE: what is plugged into what
 * @BUSBAR_PAGE_DEVICE: one device in full
 * @BUSBAR_PAGE_PORTS: ports, free ones included
 * @BUSBAR_PAGE_BOARD: the board and where lanes come from
 * @BUSBAR_PAGE_MEMORY: memory modules
 * @BUSBAR_PAGE_POWER: USB-C, chargers and batteries
 * @BUSBAR_PAGE_NETWORK: network links
 * @BUSBAR_PAGE_STORAGE: drives and their health
 * @BUSBAR_PAGE_ISSUES: what is wrong and what to try
 * @BUSBAR_PAGE_LOG: what was plugged in and out
 * @BUSBAR_PAGE_FLEET: the computers that share a folder with this one
 */
typedef enum
{
	BUSBAR_PAGE_SUMMARY,
	BUSBAR_PAGE_DEVICES,
	BUSBAR_PAGE_TREE,
	BUSBAR_PAGE_DEVICE,
	BUSBAR_PAGE_PORTS,
	BUSBAR_PAGE_BOARD,
	BUSBAR_PAGE_MEMORY,
	BUSBAR_PAGE_POWER,
	BUSBAR_PAGE_NETWORK,
	BUSBAR_PAGE_STORAGE,
	BUSBAR_PAGE_ISSUES,
	BUSBAR_PAGE_LOG,
	BUSBAR_PAGE_FLEET
} BusbarPage;

/* outside the enumeration: inside, bindings would name its members badly */
#define BUSBAR_N_PAGES (BUSBAR_PAGE_FLEET + 1)

/**
 * BusbarState:
 * @snapshot: what the last scan saw
 * @events: (element-type BusbarEvent): the log, oldest first
 * @fleet: (element-type BusbarMachine): what other computers wrote
 * @issues: (element-type BusbarIssue): what the rules make of the scan
 *   and the log
 *
 * Everything a page is made of.  It never changes; a new scan makes a new
 * one.
 */
struct _BusbarState
{
	BusbarSnapshot *snapshot;
	GPtrArray      *events;
	GPtrArray      *fleet;
	GPtrArray      *issues;
	/*< private >*/
	gint            ref_count;
};

/**
 * BusbarPageOptions:
 * @filter: (nullable): the filter language, see busbar_query_get_help()
 * @device: (nullable): for %BUSBAR_PAGE_DEVICE, a handle or a name
 * @show_all: list hubs and controllers too
 * @show_ids: show serial numbers and addresses
 * @sort: (nullable): the column to sort tables by, with a "-" before it
 *   for the largest first
 *
 * What to put on a page.  All zero is a good default.
 */
typedef struct
{
	const gchar *filter;
	const gchar *device;
	gboolean     show_all;
	gboolean     show_ids;
	const gchar *sort;
} BusbarPageOptions;

/**
 * BusbarRenderOptions:
 * @format: what to write
 * @width: for text, how many columns there are, or 0 for no limit
 * @color: for text, whether to use terminal colours
 * @theme: (nullable): colours for text and HTML
 *
 * How a page is written.
 */
typedef struct
{
	BusbarFormat  format;
	guint         width;
	gboolean      color;
	BusbarTheme  *theme;
} BusbarRenderOptions;

GType
busbar_state_get_type(void) G_GNUC_CONST;

BusbarState *
busbar_state_new(
	BusbarSnapshot *snapshot,
	GPtrArray      *events,
	GPtrArray      *fleet
);

BusbarState *
busbar_state_ref(
	BusbarState *self
);

void
busbar_state_unref(
	BusbarState *self
);

const gchar *
busbar_page_get_name(
	BusbarPage page
);

const gchar *
busbar_page_get_title(
	BusbarPage page
);

const gchar *
busbar_page_get_description(
	BusbarPage page
);

const gchar *
busbar_page_get_icon_name(
	BusbarPage page
);

gboolean
busbar_page_from_name(
	const gchar *name,
	BusbarPage  *page
);

BusbarDocument *
busbar_page_build(
	BusbarPage                page,
	const BusbarState        *state,
	const BusbarPageOptions  *options,
	GError                  **error
);

BusbarDocument *
busbar_report_build(
	const BusbarState       *state,
	const BusbarPageOptions *options
);

gchar *
busbar_page_to_data(
	BusbarPage                page,
	const BusbarState        *state,
	const BusbarPageOptions  *options,
	gboolean                  yaml,
	GError                  **error
);

gchar *
busbar_report_to_data(
	const BusbarState       *state,
	const BusbarPageOptions *options,
	gboolean                 yaml
);

gchar *
busbar_page_render(
	BusbarPage                  page,
	const BusbarState          *state,
	const BusbarPageOptions    *options,
	const BusbarRenderOptions  *render,
	GError                    **error
);

gchar *
busbar_report_render(
	const BusbarState         *state,
	const BusbarPageOptions   *options,
	const BusbarRenderOptions *render
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarState, busbar_state_unref)

G_END_DECLS

#endif /* BUSBAR_PAGE_H */
