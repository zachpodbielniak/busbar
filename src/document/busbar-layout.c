/* busbar-layout.c - a document as lines of text, before they get colours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"

#include <string.h>

#define CELL(row, i) ((const BusbarCell *)g_ptr_array_index((row)->cells, (i)))
#define ROW(block, i) ((const BusbarRow *)g_ptr_array_index((block)->rows, (i)))

/* ── widths ──────────────────────────────────────────────────────────── */

static guint
char_width(
	gunichar c
){
	return g_unichar_iszerowidth(c) ? 0 : g_unichar_iswide(c) ? 2 : 1;
}

/**
 * busbar_text_get_width:
 * @text: a text
 *
 * Returns: how many columns it takes; wide characters take two
 */
guint
busbar_text_get_width(
	const gchar *text
){
	guint width = 0;
	const gchar *p;

	for (p = text; *p != '\0'; p = g_utf8_next_char(p))
		width += char_width(g_utf8_get_char(p));
	return width;
}

/**
 * busbar_text_fit:
 * @text: a text
 * @width: how many columns it may take
 * @pad: whether to fill what is left with spaces
 *
 * Returns: (transfer full): @text, cut with "…" when it is too long
 */
gchar *
busbar_text_fit(
	const gchar *text,
	guint        width,
	gboolean     pad
){
	GString *out = g_string_new(NULL);
	gboolean cut = busbar_text_get_width(text) > width;
	guint used = 0;
	const gchar *p;

	for (p = text; *p != '\0' && width > 0; p = g_utf8_next_char(p))
	{
		gunichar c = g_utf8_get_char(p);

		if (used + char_width(c) > width - (cut ? 1 : 0))
			break;
		g_string_append_unichar(out, c);
		used += char_width(c);
	}
	if (cut && width > 0)
	{
		g_string_append(out, "…");
		used++;
	}
	for (; pad && used < width; used++)
		g_string_append_c(out, ' ');
	return g_string_free_and_steal(out);
}

/* ── building lines ──────────────────────────────────────────────────── */

static void
span_free(
	gpointer data
){
	g_free(((BusbarSpan *)data)->text);
	g_free(data);
}

static void
line_free(
	gpointer data
){
	BusbarLine *line = (BusbarLine *)data;

	g_ptr_array_unref(line->spans);
	g_free(line->link);
	g_free(line);
}

typedef struct
{
	GPtrArray       *lines;
	BusbarLine      *line;	/* the last of them */
	guint            width;
	guint            row;	/* the number of the last row */
	const BusbarRow *of;	/* the row that new lines belong to, or NULL */
} Layout;

static void
new_line(
	Layout *l
){
	BusbarLine *line = g_new0(BusbarLine, 1);

	line->spans = g_ptr_array_new_with_free_func(span_free);
	if (l->of != NULL)
	{
		line->row = l->row;
		line->link = g_strdup(l->of->link);
	}
	g_ptr_array_add(l->lines, line);
	l->line = line;
}

/* The lines from here on belong to @row, or to none. */
static void
begin_row(
	Layout          *l,
	const BusbarRow *row
){
	l->of = row;
	if (row != NULL)
		l->row++;
}

/* Takes @text. */
static void
add_span(
	Layout     *l,
	gchar      *text,
	BusbarTone  tone,
	gboolean    is_bold
){
	BusbarSpan *span = g_new0(BusbarSpan, 1);

	span->text = text;
	span->tone = tone;
	span->is_bold = is_bold;
	g_ptr_array_add(l->line->spans, span);
}

static void
add_spaces(
	Layout *l,
	guint   n
){
	if (n > 0)
		add_span(l, g_strnfill(n, ' '), BUSBAR_TONE_NORMAL, FALSE);
}

/* @text over as many lines as it needs, each after the first starting
 * with @indent spaces. */
static void
add_wrapped(
	Layout      *l,
	const gchar *text,
	guint        indent,
	BusbarTone   tone,
	gboolean     is_bold
){
	g_auto(GStrv) words = g_strsplit(text, " ", -1);
	g_autoptr(GString) part = g_string_new(NULL);
	guint room = l->width > indent + 20 ? l->width - indent : 20;
	guint used = 0;
	guint i;

	for (i = 0; words[i] != NULL; i++)
	{
		guint width = busbar_text_get_width(words[i]);

		if (width == 0)
			continue;
		if (used > 0 && used + 1 + width > room)
		{
			add_span(l, g_strdup(part->str), tone, is_bold);
			g_string_truncate(part, 0);
			new_line(l);
			add_spaces(l, indent);
			used = 0;
		}
		else if (used > 0)
		{
			g_string_append_c(part, ' ');
			used++;
		}
		g_string_append(part, words[i]);
		used += width;
	}
	add_span(l, g_strdup(part->str), tone, is_bold);
}

/* ── blocks ──────────────────────────────────────────────────────────── */

/* A page is often one table in sections: every section gets the widths
 * that fit all of them, and the first alone names the columns. */
static void
add_table(
	Layout            *l,
	BusbarDocument    *document,
	const BusbarBlock *block
){
	guint n = block->columns->len;
	g_autofree guint *widths = g_new0(guint, n + 1);
	gboolean is_first = TRUE;
	gboolean is_before = TRUE;
	guint total = 0;
	guint t;
	guint i;
	guint k;

	for (k = 0; k < n; k++)
		widths[k] = busbar_text_get_width((const gchar *)g_ptr_array_index(block->columns, k));
	for (t = 0; t < document->blocks->len; t++)
	{
		const BusbarBlock *other = (const BusbarBlock *)g_ptr_array_index(document->blocks, t);

		is_before = is_before && other != block;
		if (!busbar_block_has_same_columns(block, other))
			continue;
		is_first = is_first && !is_before;
		for (i = 0; i < other->rows->len; i++)
			for (k = 0; k < n && k < ROW(other, i)->cells->len; k++)
				widths[k] = MAX(widths[k], busbar_text_get_width(CELL(ROW(other, i), k)->text));
	}
	for (k = 0; k < n; k++)
		total += widths[k] + 2;
	/* far too wide: the last columns, which matter least, go altogether
	 * before every other one is cut to nothing */
	while (n > 3 && total - widths[0] + MIN(widths[0], 24) > l->width + 2)
		total -= widths[--n] + 2;
	/* too wide: the widest column gives way, a space at a time.  The first
	 * says what a row is, so it counts as half as wide as it is. */
	while (total > l->width + 2)
	{
		guint widest = 0;

		for (k = 1; k < n; k++)
			if (widths[k] > (widest == 0 ? widths[0] / 2 : widths[widest]))
				widest = k;
		if (widest == 0 && widths[0] <= 16)
			for (k = 1; k < n; k++)
				if (widths[k] > 8 && (widest == 0 || widths[k] > widths[widest]))
					widest = k;
		if (widths[widest] <= 8)
			break;
		widths[widest]--;
		total--;
	}

	if (is_first)
	{
		new_line(l);
		for (k = 0; k < n; k++)
		{
			add_span(l, busbar_text_fit((const gchar *)g_ptr_array_index(block->columns, k), widths[k], k + 1 < n), BUSBAR_TONE_DIM, FALSE);
			add_spaces(l, k + 1 < n ? 2 : 0);
		}
	}
	for (i = 0; i < block->rows->len; i++)
	{
		const BusbarRow *row = ROW(block, i);

		begin_row(l, row);
		new_line(l);
		for (k = 0; k < n && k < row->cells->len; k++)
		{
			add_span(l, busbar_text_fit(CELL(row, k)->text, widths[k], k + 1 < n), CELL(row, k)->tone, FALSE);
			add_spaces(l, k + 1 < n ? 2 : 0);
		}
	}
	begin_row(l, NULL);
}

static void
add_facts(
	Layout            *l,
	const BusbarBlock *block
){
	guint widest = 0;
	guint i;

	for (i = 0; i < block->rows->len; i++)
		widest = MAX(widest, busbar_text_get_width(CELL(ROW(block, i), 0)->text));
	for (i = 0; i < block->rows->len; i++)
	{
		const BusbarRow *row = ROW(block, i);

		new_line(l);
		add_span(l, busbar_text_fit(CELL(row, 0)->text, widest, TRUE), BUSBAR_TONE_DIM, FALSE);
		add_spaces(l, 2);
		add_wrapped(l, CELL(row, 1)->text, widest + 2, CELL(row, 1)->tone, FALSE);
	}
}

static void
add_list(
	Layout            *l,
	const BusbarBlock *block
){
	guint i;

	for (i = 0; i < block->rows->len; i++)
	{
		const BusbarRow *row = ROW(block, i);
		BusbarTone tone = CELL(row, 0)->tone;

		begin_row(l, row);
		new_line(l);
		add_span(l, g_strdup(tone == BUSBAR_TONE_BAD ? "✗ " : tone == BUSBAR_TONE_WARNING ? "! " : tone == BUSBAR_TONE_GOOD ? "✓ " : "• "),
		         tone, FALSE);
		add_wrapped(l, CELL(row, 0)->text, 2, BUSBAR_TONE_NORMAL, row->cells->len > 1);
		if (row->cells->len > 1 && *CELL(row, 1)->text != '\0')
		{
			new_line(l);
			add_spaces(l, 2);
			add_wrapped(l, CELL(row, 1)->text, 2, BUSBAR_TONE_DIM, FALSE);
		}
	}
	begin_row(l, NULL);
}

static void
add_tiles(
	Layout            *l,
	const BusbarBlock *block
){
	guint used = 0;
	guint i;

	new_line(l);
	for (i = 0; i < block->rows->len; i++)
	{
		const BusbarCell *number = CELL(ROW(block, i), 0);
		const BusbarCell *label = CELL(ROW(block, i), 1);
		guint width = busbar_text_get_width(number->text) + 1 + busbar_text_get_width(label->text);

		if (used > 0 && used + 3 + width > l->width)
		{
			new_line(l);
			used = 0;
		}
		else if (used > 0)
		{
			add_spaces(l, 3);
			used += 3;
		}
		add_span(l, g_strdup(number->text), number->tone, TRUE);
		add_span(l, g_strconcat(" ", label->text, NULL), BUSBAR_TONE_NORMAL, FALSE);
		used += width;
	}
}

/**
 * busbar_document_layout:
 * @self: a document
 * @width: how many columns there are, or 0 for no limit
 *
 * Breaks a document into lines.  Under 20 columns it is laid out for 20,
 * and whoever draws it cuts.
 *
 * Returns: (transfer container) (element-type BusbarLine): its lines
 */
GPtrArray *
busbar_document_layout(
	BusbarDocument *self,
	guint           width
){
	Layout l;
	guint i;

	memset(&l, 0, sizeof l);
	l.lines = g_ptr_array_new_with_free_func(line_free);
	l.width = width > 0 ? MAX(width, 20) : 100000;
	for (i = 0; i < self->blocks->len; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(self->blocks, i);
		gboolean after_heading = i > 0 && ((const BusbarBlock *)g_ptr_array_index(self->blocks, i - 1))->kind == BUSBAR_BLOCK_HEADING;

		if (i > 0 && !after_heading)
			new_line(&l);
		switch (block->kind)
		{
		case BUSBAR_BLOCK_HEADING:
			new_line(&l);
			add_wrapped(&l, block->text, 0, BUSBAR_TONE_ACCENT, TRUE);
			break;
		case BUSBAR_BLOCK_TEXT:
			new_line(&l);
			add_wrapped(&l, block->text, 0, block->tone, FALSE);
			break;
		case BUSBAR_BLOCK_TILES:
			add_tiles(&l, block);
			break;
		case BUSBAR_BLOCK_FACTS:
			add_facts(&l, block);
			break;
		case BUSBAR_BLOCK_TABLE:
			add_table(&l, self, block);
			break;
		case BUSBAR_BLOCK_LIST:
			add_list(&l, block);
			break;
		default:
			break;
		}
	}
	return l.lines;
}
