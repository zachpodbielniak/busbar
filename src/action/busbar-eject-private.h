/* busbar-eject-private.h - takes a drive out of use through UDisks2
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_EJECT_PRIVATE_H
#define BUSBAR_EJECT_PRIVATE_H

#include "busbar.h"

G_BEGIN_DECLS

/* One call to UDisks2. */
typedef struct
{
	gchar       *path;
	const gchar *interface;
	const gchar *method;
	gboolean     is_last;	/* after this the drive is gone */
} BusbarEjectStep;

/* Pure: what to call, in order, for the drive that /dev/@block is on. */
GPtrArray *
busbar_eject_plan(
	GVariant     *objects,
	const gchar  *block,
	GError      **error
);

/* @before_last is called right before the step that removes the drive. */
void
busbar_eject_async(
	const gchar         *block,
	GFunc                before_last,
	gpointer             before_last_data,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_eject_finish(
	GAsyncResult  *result,
	GError       **error
);

G_END_DECLS

#endif /* BUSBAR_EJECT_PRIVATE_H */
