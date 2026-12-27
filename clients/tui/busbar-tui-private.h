/* busbar-tui-private.h - the terminal client's own state
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_TUI_PRIVATE_H
#define BUSBAR_TUI_PRIVATE_H

#include "busbar-client.h"

typedef struct _Tui Tui;

typedef void (*TextFunc)(Tui *tui, const gchar *text);

typedef enum
{
	MODE_PAGE,	/* keys move about and do things */
	MODE_INPUT,	/* keys write in the bottom line */
	MODE_MENU,	/* keys choose from a list */
	MODE_HELP	/* any key goes back */
} Mode;

/* One line of a menu. */
typedef struct
{
	gchar *value;	/* what the callback gets */
	gchar *label;
	gchar *note;	/* NULL, or more, dimmed */
} MenuItem;

/* Where things are on the screen, set by drawing and read by the mouse. */
typedef struct
{
	gint height;
	gint width;
	gint side_width;	/* 0 when there is no room */
	gint body_x;
	gint body_width;
	gint body_height;	/* it starts on line 1 */
	gint detail_width;	/* 0 when there is no room */
} Screen;

struct _Tui
{
	BusbarApp           *app;
	const ClientOptions *options;
	GMainLoop           *loop;
	guint                draw_id;
	Screen               screen;
	Mode                 mode;

	/* what is looked at */
	BusbarPage           page;
	gchar               *opened;	/* a device's handle: it fills the page */
	gchar               *filter;
	gchar               *sort;	/* as in BusbarPageOptions, or NULL */
	gboolean             show_all;
	gboolean             show_ids;

	/* the page as lines, and where one is in it */
	GPtrArray           *lines;	/* BusbarLine */
	GPtrArray           *columns;	/* the names of the page's columns */
	guint                n_rows;
	guint                row;	/* the chosen one, from 1, or 0 */
	guint                top;	/* the first line shown */
	guint                back_row;	/* where to return to from a device */
	GPtrArray           *detail;	/* BusbarLine: the chosen device */

	/* the bottom line */
	gchar               *message;
	BusbarTone           message_tone;
	guint                message_id;
	gchar               *prompt;
	GString             *input;
	TextFunc             on_input;	/* with Enter */
	TextFunc             on_typing;	/* with every key; NULL for none */
	gchar               *before;	/* what Escape goes back to */

	/* the menu */
	gchar               *menu_title;
	GPtrArray           *menu;	/* MenuItem */
	guint                menu_index;
	guint                menu_top;
	TextFunc             on_pick;
	TextFunc             on_move;	/* NULL for none */
	gchar               *subject;	/* the device or setting it is about */
	gchar               *subject_path;
	gboolean             whole;	/* export: every page */
};

/* A key and what it does. */
typedef struct
{
	gint         key;
	const gchar *shown;
	const gchar *help;
	void       (*run)(Tui *tui);
} Key;

/* busbar-tui.c */
const Key *
busbar_tui_get_keys(
	guint *n_keys
);

const Key *
busbar_tui_get_action_key(
	BusbarAction action
);

gboolean
busbar_tui_next_page(
	gint *page,
	gint  step
);

/* busbar-tui-draw.c */
void
busbar_tui_apply_theme(
	BusbarTheme *theme
);

void
busbar_tui_measure(
	Tui *tui
);

void
busbar_tui_draw(
	Tui *tui
);

#endif /* BUSBAR_TUI_PRIVATE_H */
