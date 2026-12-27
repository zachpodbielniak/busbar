/* busbar-app.h - everything together: what a client talks to
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_APP_H
#define BUSBAR_APP_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <gio/gio.h>
#include "core/busbar-types.h"
#include "config/busbar-config.h"
#include "document/busbar-page.h"
#include "model/busbar-device.h"
#include "theme/busbar-theme.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_APP (busbar_app_get_type())
G_DECLARE_FINAL_TYPE(BusbarApp, busbar_app, BUSBAR, APP, GObject)

BusbarApp *
busbar_app_new(
	const gchar *root
);

void
busbar_app_load_async(
	BusbarApp           *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_load_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

void
busbar_app_refresh_async(
	BusbarApp           *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_refresh_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

void
busbar_app_sync_fleet_async(
	BusbarApp           *self,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_sync_fleet_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

void
busbar_app_start_watching(
	BusbarApp *self
);

void
busbar_app_stop_watching(
	BusbarApp *self
);

gboolean
busbar_app_is_recording(
	BusbarApp *self
);

BusbarState *
busbar_app_get_state(
	BusbarApp *self
);

BusbarConfig *
busbar_app_get_config(
	BusbarApp *self
);

const gchar *
busbar_app_get_config_path(
	BusbarApp *self
);

GListModel *
busbar_app_get_themes(
	BusbarApp *self
);

BusbarTheme *
busbar_app_get_theme(
	BusbarApp *self
);

gboolean
busbar_app_set_theme(
	BusbarApp    *self,
	const gchar  *name,
	GError      **error
);

void
busbar_app_configure_async(
	BusbarApp           *self,
	const gchar         *name,
	const gchar         *value,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_configure_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

void
busbar_app_rename_async(
	BusbarApp           *self,
	const gchar         *device,
	const gchar         *name,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_rename_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

void
busbar_app_place_async(
	BusbarApp           *self,
	const gchar         *device,
	BusbarPlacement      placement,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_place_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

void
busbar_app_eject_async(
	BusbarApp           *self,
	const gchar         *device,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

gboolean
busbar_app_eject_finish(
	BusbarApp     *self,
	GAsyncResult  *result,
	GError       **error
);

gchar *
busbar_app_get_search_uri(
	BusbarApp    *self,
	const gchar  *device,
	GError      **error
);

G_END_DECLS

#endif /* BUSBAR_APP_H */
