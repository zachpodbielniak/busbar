/* busbar-error.h - the error domain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_ERROR_H
#define BUSBAR_ERROR_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib.h>

G_BEGIN_DECLS

/**
 * BUSBAR_ERROR:
 *
 * The error domain of libbusbar; codes are #BusbarError.
 */
#define BUSBAR_ERROR (busbar_error_quark())

/**
 * BusbarError:
 * @BUSBAR_ERROR_FAILED: something went wrong that has no code of its own
 * @BUSBAR_ERROR_INVALID: a file, an option or a value is not valid
 * @BUSBAR_ERROR_NOT_FOUND: no device, theme or page matches
 * @BUSBAR_ERROR_AMBIGUOUS: a name matches several devices
 * @BUSBAR_ERROR_NOT_SUPPORTED: this build or this device cannot do it
 * @BUSBAR_ERROR_REFUSED: the system refused, and says why in the message
 * @BUSBAR_ERROR_TIMED_OUT: a source did not answer in time
 */
typedef enum
{
	BUSBAR_ERROR_FAILED,
	BUSBAR_ERROR_INVALID,
	BUSBAR_ERROR_NOT_FOUND,
	BUSBAR_ERROR_AMBIGUOUS,
	BUSBAR_ERROR_NOT_SUPPORTED,
	BUSBAR_ERROR_REFUSED,
	BUSBAR_ERROR_TIMED_OUT
} BusbarError;

GQuark
busbar_error_quark(void);

G_END_DECLS

#endif /* BUSBAR_ERROR_H */
