/* busbar-config-private.h - reading and changing the YAML files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_CONFIG_PRIVATE_H
#define BUSBAR_CONFIG_PRIVATE_H

#include "busbar.h"

G_BEGIN_DECLS

/* All of these block: worker threads only. */

gboolean
busbar_config_load_file(
	BusbarConfig  *self,
	const gchar   *path,
	GError       **error
);

GHashTable *
busbar_yaml_read_section(
	const gchar  *path,
	const gchar  *section,
	GError      **error
);

gboolean
busbar_yaml_set(
	const gchar       *path,
	const gchar       *section,
	const gchar       *key,
	const gchar       *value,
	BusbarConfigKind   kind,
	GError           **error
);

G_END_DECLS

#endif /* BUSBAR_CONFIG_PRIVATE_H */
