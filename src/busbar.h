/* busbar.h - the one header a program using libbusbar includes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_H
#define BUSBAR_H

#define BUSBAR_INSIDE

#include "core/busbar-types.h"
#include "core/busbar-error.h"
#include "model/busbar-speed.h"
#include "model/busbar-device.h"
#include "model/busbar-snapshot.h"
#include "probe/busbar-probe.h"
#include "history/busbar-event.h"
#include "rules/busbar-issue.h"
#include "rules/busbar-query.h"
#include "theme/busbar-theme.h"
#include "config/busbar-config.h"
#include "fleet/busbar-fleet.h"
#include "action/busbar-action.h"
#include "document/busbar-document.h"
#include "document/busbar-layout.h"
#include "document/busbar-page.h"
#include "util/busbar-output.h"
#include "core/busbar-app.h"
#include "mcp/busbar-mcp.h"
#include "busbar-version.h"

#undef BUSBAR_INSIDE

#endif /* BUSBAR_H */
