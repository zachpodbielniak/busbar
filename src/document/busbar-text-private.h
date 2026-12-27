/* busbar-text-private.h - makes a text from outside safe to show
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_TEXT_PRIVATE_H
#define BUSBAR_TEXT_PRIVATE_H

#include <glib.h>

G_BEGIN_DECLS

gchar *
busbar_clean_text(
	const gchar *text
);

G_END_DECLS

#endif /* BUSBAR_TEXT_PRIVATE_H */
