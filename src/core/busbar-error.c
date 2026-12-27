/* busbar-error.c - the error domain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"

/**
 * busbar_error_quark:
 *
 * Returns: the quark of %BUSBAR_ERROR
 */
G_DEFINE_QUARK(busbar-error-quark, busbar_error)
