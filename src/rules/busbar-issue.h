/* busbar-issue.h - what is wrong, and what to try
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Derived from Plugged, Copyright (C) 2026 Plugged contributors (NOTICE).
 */

#ifndef BUSBAR_ISSUE_H
#define BUSBAR_ISSUE_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_ISSUE (busbar_issue_get_type())

/**
 * BusbarSeverity:
 * @BUSBAR_SEVERITY_BAD: something does not work or is about to stop
 * @BUSBAR_SEVERITY_WARNING: something works worse than it could
 * @BUSBAR_SEVERITY_INFO: worth knowing; may well be fine
 *
 * How much an issue matters, worst first.
 */
typedef enum
{
	BUSBAR_SEVERITY_BAD,
	BUSBAR_SEVERITY_WARNING,
	BUSBAR_SEVERITY_INFO
} BusbarSeverity;

/**
 * BusbarIssueKind:
 * @BUSBAR_ISSUE_DROPOUT: a drive disappeared and came back
 * @BUSBAR_ISSUE_DRIVER: nothing drives a device
 * @BUSBAR_ISSUE_SPEED: a link runs below what the device can do
 * @BUSBAR_ISSUE_NETWORK: a network link is slow, broken or weak
 * @BUSBAR_ISSUE_HEALTH: a drive reports a problem with itself
 * @BUSBAR_ISSUE_POWER: a charger or a battery is not up to it
 */
typedef enum
{
	BUSBAR_ISSUE_DROPOUT,
	BUSBAR_ISSUE_DRIVER,
	BUSBAR_ISSUE_SPEED,
	BUSBAR_ISSUE_NETWORK,
	BUSBAR_ISSUE_HEALTH,
	BUSBAR_ISSUE_POWER
} BusbarIssueKind;

/**
 * BusbarIssue:
 * @device: (nullable): the handle of the device it is about
 * @kind: what sort of problem
 * @severity: how much it matters
 * @title: one line
 * @advice: what to try
 */
struct _BusbarIssue
{
	gchar           *device;
	BusbarIssueKind  kind;
	BusbarSeverity   severity;
	gchar           *title;
	gchar           *advice;
};

GType
busbar_issue_get_type(void) G_GNUC_CONST;

BusbarIssue *
busbar_issue_copy(
	const BusbarIssue *self
);

void
busbar_issue_free(
	BusbarIssue *self
);

GPtrArray *
busbar_find_issues(
	const BusbarSnapshot *snapshot,
	GPtrArray            *events,
	gint64                since
);

GPtrArray *
busbar_device_get_notes(
	const BusbarDevice *device
);

const gchar *
busbar_severity_get_name(
	BusbarSeverity severity
);

const gchar *
busbar_issue_kind_get_label(
	BusbarIssueKind kind
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarIssue, busbar_issue_free)

G_END_DECLS

#endif /* BUSBAR_ISSUE_H */
