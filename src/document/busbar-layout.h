/* busbar-layout.h - a document as lines of text, before they get colours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For whoever draws in a grid of characters.  The command line turns the
 * lines into escape sequences, the terminal client into curses calls, and
 * so both break and align the same way.
 */

#ifndef BUSBAR_LAYOUT_H
#define BUSBAR_LAYOUT_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include "document/busbar-document.h"

G_BEGIN_DECLS

/**
 * BusbarSpan:
 * @text: some text
 * @tone: what it means
 * @is_bold: whether it stands out
 *
 * A piece of a line that looks the same all through.
 */
typedef struct
{
	gchar      *text;
	BusbarTone  tone;
	gboolean    is_bold;
} BusbarSpan;

/**
 * BusbarLine:
 * @spans: (element-type BusbarSpan): what is on it
 * @link: (nullable): the handle of the device it is about
 * @row: which row of the document it belongs to, counted from 1, or 0
 *   when it is no row of a table or list
 *
 * A line.  A row that is too long for one has several, with the same @row.
 */
typedef struct
{
	GPtrArray *spans;
	gchar     *link;
	guint      row;
} BusbarLine;

GPtrArray *
busbar_document_layout(
	BusbarDocument *self,
	guint           width
);

guint
busbar_text_get_width(
	const gchar *text
);

gchar *
busbar_text_fit(
	const gchar *text,
	guint        width,
	gboolean     pad
);

G_END_DECLS

#endif /* BUSBAR_LAYOUT_H */
