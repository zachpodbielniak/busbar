/* busbar-version.c - the version of the library at run time
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"

/**
 * busbar_get_version_string:
 *
 * The version of the library in use, which can be newer than the headers a
 * program was built with.
 *
 * Returns: (transfer none): the version, as "0.1.0"
 */
const gchar *
busbar_get_version_string(void)
{
	return BUSBAR_VERSION_STRING;
}
