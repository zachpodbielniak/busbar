/* busbar-config.h - the settings, from one table that also documents them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_CONFIG_H
#define BUSBAR_CONFIG_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_CONFIG (busbar_config_get_type())
G_DECLARE_FINAL_TYPE(BusbarConfig, busbar_config, BUSBAR, CONFIG, GObject)

/**
 * BusbarConfigKind:
 * @BUSBAR_CONFIG_BOOL: true or false
 * @BUSBAR_CONFIG_INT: a whole number
 * @BUSBAR_CONFIG_TEXT: any text
 */
typedef enum
{
	BUSBAR_CONFIG_BOOL,
	BUSBAR_CONFIG_INT,
	BUSBAR_CONFIG_TEXT
} BusbarConfigKind;

/**
 * BusbarConfigKey:
 * @name: "section.key", as in the file
 * @kind: what it holds
 * @standard: its value when nobody set it
 * @choices: (nullable): the only values it takes, with a "|" between them
 * @least: for a number, the least it can be
 * @most: for a number, the most
 * @description: what it does
 */
typedef struct
{
	const gchar      *name;
	BusbarConfigKind  kind;
	const gchar      *standard;
	const gchar      *choices;
	gint              least;
	gint              most;
	const gchar      *description;
} BusbarConfigKey;

const BusbarConfigKey *
busbar_config_get_keys(
	guint *n_keys
);

BusbarConfig *
busbar_config_new(void);

const gchar *
busbar_config_get_text(
	BusbarConfig *self,
	const gchar  *name
);

gint
busbar_config_get_int(
	BusbarConfig *self,
	const gchar  *name
);

gboolean
busbar_config_get_bool(
	BusbarConfig *self,
	const gchar  *name
);

gboolean
busbar_config_set(
	BusbarConfig  *self,
	const gchar   *name,
	const gchar   *value,
	GError       **error
);

gchar *
busbar_config_to_yaml(
	BusbarConfig *self
);

G_END_DECLS

#endif /* BUSBAR_CONFIG_H */
