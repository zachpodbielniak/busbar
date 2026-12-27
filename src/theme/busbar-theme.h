/* busbar-theme.h - colour themes shared by every client and by reports
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_THEME_H
#define BUSBAR_THEME_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <gio/gio.h>
#include "core/busbar-types.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_THEME (busbar_theme_get_type())
G_DECLARE_FINAL_TYPE(BusbarTheme, busbar_theme, BUSBAR, THEME, GObject)

/**
 * BusbarThemeVariant:
 * @BUSBAR_THEME_SYSTEM: follows the desktop
 * @BUSBAR_THEME_LIGHT: dark text on a light background
 * @BUSBAR_THEME_DARK: light text on a dark background
 */
typedef enum
{
	BUSBAR_THEME_SYSTEM,
	BUSBAR_THEME_LIGHT,
	BUSBAR_THEME_DARK
} BusbarThemeVariant;

/**
 * BusbarColor:
 * @BUSBAR_COLOR_WINDOW_BG: behind everything
 * @BUSBAR_COLOR_WINDOW_FG: text
 * @BUSBAR_COLOR_VIEW_BG: behind lists and tables
 * @BUSBAR_COLOR_HEADER_BG: the bar at the top
 * @BUSBAR_COLOR_SIDEBAR_BG: the list of pages
 * @BUSBAR_COLOR_CARD_BG: cards and tiles
 * @BUSBAR_COLOR_POPOVER_BG: menus and dialogs
 * @BUSBAR_COLOR_ACCENT_BG: behind what is chosen
 * @BUSBAR_COLOR_ACCENT_FG: text on @BUSBAR_COLOR_ACCENT_BG
 * @BUSBAR_COLOR_ACCENT: accented text
 * @BUSBAR_COLOR_DESTRUCTIVE: behind a dangerous button
 * @BUSBAR_COLOR_SUCCESS: good news
 * @BUSBAR_COLOR_WARNING: a warning
 * @BUSBAR_COLOR_ERROR: bad news
 * @BUSBAR_COLOR_LINK: links
 * @BUSBAR_COLOR_SELECTION_BG: behind a selected row
 * @BUSBAR_COLOR_SELECTION_FG: text on a selected row
 * @BUSBAR_COLOR_DIM: less important text
 */
typedef enum
{
	BUSBAR_COLOR_WINDOW_BG,
	BUSBAR_COLOR_WINDOW_FG,
	BUSBAR_COLOR_VIEW_BG,
	BUSBAR_COLOR_HEADER_BG,
	BUSBAR_COLOR_SIDEBAR_BG,
	BUSBAR_COLOR_CARD_BG,
	BUSBAR_COLOR_POPOVER_BG,
	BUSBAR_COLOR_ACCENT_BG,
	BUSBAR_COLOR_ACCENT_FG,
	BUSBAR_COLOR_ACCENT,
	BUSBAR_COLOR_DESTRUCTIVE,
	BUSBAR_COLOR_SUCCESS,
	BUSBAR_COLOR_WARNING,
	BUSBAR_COLOR_ERROR,
	BUSBAR_COLOR_LINK,
	BUSBAR_COLOR_SELECTION_BG,
	BUSBAR_COLOR_SELECTION_FG,
	BUSBAR_COLOR_DIM
} BusbarColor;

/* outside the enumeration: inside, bindings would name its members badly */
#define BUSBAR_N_COLORS (BUSBAR_COLOR_DIM + 1)

BusbarTheme *
busbar_theme_get_builtin(
	const gchar *name
);

GListModel *
busbar_theme_list_builtin(void);

void
busbar_theme_list_async(
	const gchar         *directory,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
);

GListModel *
busbar_theme_list_finish(
	GAsyncResult  *result,
	GError       **error
);

BusbarTheme *
busbar_theme_new_from_data(
	const gchar  *name,
	const gchar  *text,
	GError      **error
);

const gchar *
busbar_theme_get_name(
	BusbarTheme *self
);

const gchar *
busbar_theme_get_label(
	BusbarTheme *self
);

BusbarThemeVariant
busbar_theme_get_variant(
	BusbarTheme *self
);

gboolean
busbar_theme_is_user_theme(
	BusbarTheme *self
);

const gchar *
busbar_theme_get_color(
	BusbarTheme *self,
	BusbarColor  color
);

void
busbar_theme_get_rgb(
	BusbarTheme *self,
	BusbarColor  color,
	guint8      *red,
	guint8      *green,
	guint8      *blue
);

gchar *
busbar_theme_get_gtk_css(
	BusbarTheme *self
);

G_END_DECLS

#endif /* BUSBAR_THEME_H */
