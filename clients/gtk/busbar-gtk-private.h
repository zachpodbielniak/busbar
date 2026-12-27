/* busbar-gtk-private.h - the GTK client's own state
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef BUSBAR_GTK_PRIVATE_H
#define BUSBAR_GTK_PRIVATE_H

#include "busbar-client.h"

#include <adwaita.h>

typedef struct
{
	BusbarApp            *app;
	const ClientOptions  *options;
	GMainLoop            *loop;

	/* what is looked at */
	BusbarPage            page;
	gchar                *chosen;	/* a device's handle, or NULL */
	gchar                *filter;
	gchar                *sort;	/* as in BusbarPageOptions, or NULL */
	gboolean              show_all;
	gboolean              show_ids;
	gboolean              cards;	/* tables as cards */
	gchar                *shown;	/* the page's content as text, to see a change */
	gchar                *shown_device;

	/* the window */
	GtkWidget            *window;
	AdwOverlaySplitView  *pages_split;
	AdwOverlaySplitView  *device_split;
	AdwWindowTitle       *title;
	AdwToastOverlay      *toasts;
	GtkListBox           *page_list;
	GtkLabel             *issue_count;
	GtkSearchBar         *search_bar;
	GtkSearchEntry       *search_entry;
	GtkScrolledWindow    *body;
	GtkScrolledWindow    *device_body;
	GtkLabel             *device_title;
	GtkWidget            *eject_button;
	GtkWidget            *spinner;
	GtkCssProvider       *colors;
	GSimpleActionGroup   *actions;
} Gui;

/* What an action of the library's list is here. */
typedef struct
{
	const gchar *key;	/* a GTK accelerator */
	const gchar *icon;
	void       (*run)(Gui *gui);
} GuiAction;

/* busbar-gtk.c */
const GuiAction *
busbar_gtk_get_action(
	BusbarAction action
);

void
busbar_gtk_say(
	Gui         *gui,
	const gchar *text
);

void
busbar_gtk_choose_device(
	Gui         *gui,
	const gchar *handle
);

void
busbar_gtk_go_to_page(
	Gui        *gui,
	BusbarPage  page
);

void
busbar_gtk_sort_by(
	Gui         *gui,
	const gchar *column
);

void
busbar_gtk_update(
	Gui *gui
);

const BusbarDevice *
busbar_gtk_get_device(
	Gui *gui
);

/* busbar-gtk-page.c */
GtkWidget *
busbar_gtk_draw_document(
	Gui            *gui,
	BusbarDocument *document,
	gboolean        cards
);

/* busbar-gtk-dialogs.c */
void
busbar_gtk_do_eject(
	Gui *gui
);

void
busbar_gtk_do_rename(
	Gui *gui
);

void
busbar_gtk_do_place(
	Gui *gui
);

void
busbar_gtk_do_search(
	Gui *gui
);

void
busbar_gtk_do_export(
	Gui *gui
);

void
busbar_gtk_do_theme(
	Gui *gui
);

void
busbar_gtk_do_configure(
	Gui *gui
);

void
busbar_gtk_show_palette(
	Gui *gui
);

void
busbar_gtk_show_help(
	Gui *gui
);

#endif /* BUSBAR_GTK_PRIVATE_H */
