/* busbar-document.h - a page as structure, before anybody draws it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every page is built once, here, and drawn many times: as text, as
 * Markdown, org or HTML, by the terminal client and by the GTK client.
 * That is what keeps them showing the same things.
 */

#ifndef BUSBAR_DOCUMENT_H
#define BUSBAR_DOCUMENT_H

#if !defined(BUSBAR_INSIDE) && !defined(BUSBAR_COMPILATION)
#error "Only <busbar.h> can be included directly."
#endif

#include <glib-object.h>
#include "core/busbar-types.h"
#include "theme/busbar-theme.h"

G_BEGIN_DECLS

#define BUSBAR_TYPE_DOCUMENT (busbar_document_get_type())

/**
 * BusbarTone:
 * @BUSBAR_TONE_NORMAL: plain
 * @BUSBAR_TONE_DIM: less important
 * @BUSBAR_TONE_ACCENT: stands out
 * @BUSBAR_TONE_GOOD: good news
 * @BUSBAR_TONE_WARNING: a warning
 * @BUSBAR_TONE_BAD: bad news
 *
 * What a piece of text means, from which a client picks a colour.
 */
typedef enum
{
	BUSBAR_TONE_NORMAL,
	BUSBAR_TONE_DIM,
	BUSBAR_TONE_ACCENT,
	BUSBAR_TONE_GOOD,
	BUSBAR_TONE_WARNING,
	BUSBAR_TONE_BAD
} BusbarTone;

/**
 * BusbarBlockKind:
 * @BUSBAR_BLOCK_HEADING: @text is a heading
 * @BUSBAR_BLOCK_TEXT: @text is a paragraph
 * @BUSBAR_BLOCK_TILES: each row is a number and what it counts
 * @BUSBAR_BLOCK_FACTS: each row is a name and a value
 * @BUSBAR_BLOCK_TABLE: rows under @columns
 * @BUSBAR_BLOCK_LIST: each row is a line and, maybe, more about it
 */
typedef enum
{
	BUSBAR_BLOCK_HEADING,
	BUSBAR_BLOCK_TEXT,
	BUSBAR_BLOCK_TILES,
	BUSBAR_BLOCK_FACTS,
	BUSBAR_BLOCK_TABLE,
	BUSBAR_BLOCK_LIST
} BusbarBlockKind;

/**
 * BusbarFormat:
 * @BUSBAR_FORMAT_TEXT: for a terminal
 * @BUSBAR_FORMAT_MARKDOWN: Markdown
 * @BUSBAR_FORMAT_ORG: org-mode
 * @BUSBAR_FORMAT_HTML: one HTML file with nothing outside it
 * @BUSBAR_FORMAT_JSON: data
 * @BUSBAR_FORMAT_YAML: the same data
 * @BUSBAR_FORMAT_CSV: the page's table
 */
typedef enum
{
	BUSBAR_FORMAT_TEXT,
	BUSBAR_FORMAT_MARKDOWN,
	BUSBAR_FORMAT_ORG,
	BUSBAR_FORMAT_HTML,
	BUSBAR_FORMAT_JSON,
	BUSBAR_FORMAT_YAML,
	BUSBAR_FORMAT_CSV
} BusbarFormat;

/**
 * BusbarCell:
 * @text: what it says; never holds a control character
 * @tone: what it means
 * @meter: how full a bar beside it is, from 0 to 1, or below 0 for none
 */
struct _BusbarCell
{
	gchar      *text;
	BusbarTone  tone;
	gdouble     meter;
};

/**
 * BusbarRow:
 * @link: (nullable): the handle of the device it is about, to open
 * @cells: (element-type BusbarCell): its cells
 */
struct _BusbarRow
{
	gchar     *link;
	GPtrArray *cells;
};

/**
 * BusbarBlock:
 * @kind: what it is
 * @level: for a heading, 1 or 2
 * @text: (nullable): for a heading or a paragraph
 * @tone: what @text means
 * @columns: (element-type utf8): for a table, its column names
 * @rows: (element-type BusbarRow): its rows
 */
struct _BusbarBlock
{
	BusbarBlockKind  kind;
	guint            level;
	gchar           *text;
	BusbarTone       tone;
	GPtrArray       *columns;
	GPtrArray       *rows;
};

/**
 * BusbarDocument:
 * @title: its title
 * @blocks: (element-type BusbarBlock): its parts, in order
 *
 * A page.
 */
struct _BusbarDocument
{
	gchar     *title;
	GPtrArray *blocks;
	/*< private >*/
	gint       ref_count;
};

GType
busbar_document_get_type(void) G_GNUC_CONST;

BusbarDocument *
busbar_document_new(
	const gchar *title
);

BusbarDocument *
busbar_document_ref(
	BusbarDocument *self
);

void
busbar_document_unref(
	BusbarDocument *self
);

BusbarBlock *
busbar_document_add_heading(
	BusbarDocument *self,
	guint           level,
	const gchar    *text
);

BusbarBlock *
busbar_document_add_text(
	BusbarDocument *self,
	BusbarTone      tone,
	const gchar    *text
);

BusbarBlock *
busbar_document_add_block(
	BusbarDocument  *self,
	BusbarBlockKind  kind
);

BusbarBlock *
busbar_document_add_table(
	BusbarDocument *self,
	const gchar    *columns
);

BusbarRow *
busbar_block_add_row(
	BusbarBlock *self,
	const gchar *link
);

BusbarCell *
busbar_row_add_cell(
	BusbarRow   *self,
	const gchar *text,
	BusbarTone   tone
);

gboolean
busbar_block_has_same_columns(
	const BusbarBlock *self,
	const BusbarBlock *other
);

gboolean
busbar_document_sort(
	BusbarDocument  *self,
	const gchar     *column,
	GError         **error
);

gchar *
busbar_document_to_text(
	BusbarDocument *self,
	guint           width,
	gboolean        color,
	BusbarTheme    *theme
);

gchar *
busbar_document_to_markdown(
	BusbarDocument *self
);

gchar *
busbar_document_to_org(
	BusbarDocument *self
);

gchar *
busbar_document_to_html(
	BusbarDocument *self,
	BusbarTheme    *theme
);

gchar *
busbar_document_to_csv(
	BusbarDocument *self
);

gboolean
busbar_format_from_name(
	const gchar  *name,
	BusbarFormat *format
);

const gchar *
busbar_format_get_name(
	BusbarFormat format
);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(BusbarDocument, busbar_document_unref)

G_END_DECLS

#endif /* BUSBAR_DOCUMENT_H */
