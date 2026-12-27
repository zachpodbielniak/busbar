/* busbar-query.h - the filter language: "bus:usb is:slow speed:<5g"
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#ifndef BUSBAR_QUERY_H
#define BUSBAR_QUERY_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_QUERY (busbar_query_get_type())

GType
busbar_query_get_type(void) G_GNUC_CONST;

BusbarQuery *
busbar_query_new(
	const gchar *text
);

BusbarQuery *
busbar_query_ref(
	BusbarQuery *self
);

void
busbar_query_unref(
	BusbarQuery *self
);

gboolean
busbar_query_is_empty(
	const BusbarQuery *self
);

gboolean
busbar_query_matches_device(
	const BusbarQuery    *self,
	const BusbarSnapshot *snapshot,
	const BusbarDevice   *device
);

gboolean
busbar_query_matches_port(
	const BusbarQuery    *self,
	const BusbarSnapshot *snapshot,
	const BusbarPort     *port
);

gboolean
busbar_query_matches_text(
	const BusbarQuery *self,
	const gchar       *text
);

const gchar *
busbar_query_get_help(void);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarQuery, busbar_query_unref)

G_END_DECLS

#endif /* BUSBAR_QUERY_H */
