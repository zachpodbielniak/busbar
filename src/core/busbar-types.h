/* busbar-types.h - declarations shared by every public header
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_TYPES_H
#define BUSBAR_TYPES_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <gio/gio.h>

G_BEGIN_DECLS

typedef struct _BusbarSpeed    BusbarSpeed;
typedef struct _BusbarFact     BusbarFact;
typedef struct _BusbarNetLink  BusbarNetLink;
typedef struct _BusbarHealth   BusbarHealth;
typedef struct _BusbarDevice   BusbarDevice;
typedef struct _BusbarPort     BusbarPort;
typedef struct _BusbarSlot     BusbarSlot;
typedef struct _BusbarBoard    BusbarBoard;
typedef struct _BusbarPower    BusbarPower;
typedef struct _BusbarSnapshot BusbarSnapshot;
typedef struct _BusbarIssue    BusbarIssue;
typedef struct _BusbarQuery    BusbarQuery;
typedef struct _BusbarEvent    BusbarEvent;
typedef struct _BusbarState    BusbarState;
typedef struct _BusbarMachine  BusbarMachine;
typedef struct _BusbarCell     BusbarCell;
typedef struct _BusbarRow      BusbarRow;
typedef struct _BusbarBlock    BusbarBlock;
typedef struct _BusbarDocument BusbarDocument;

G_END_DECLS

#endif /* BUSBAR_TYPES_H */
