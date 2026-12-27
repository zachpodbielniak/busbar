/* busbar-mcp.h - the pages as read-only tools for AI agents
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_MCP_H
#define BUSBAR_MCP_H

#include "core/busbar-app.h"

G_BEGIN_DECLS

gboolean
busbar_mcp_is_supported(void);

void
busbar_mcp_serve_async(
	BusbarApp           *app,
	GInputStream        *input,
	GOutputStream       *output,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_mcp_serve_finish(
	BusbarApp     *app,
	GAsyncResult  *result,
	GError       **error
);

G_END_DECLS

#endif /* BUSBAR_MCP_H */
