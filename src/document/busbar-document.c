/* busbar-document.c - a page as structure, before anybody draws it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A device picks its own name, and a hostile one can put anything in it.
 * Every text is cleaned as it enters a document, so no renderer and no
 * client ever sees an escape sequence or a direction override.
 */

#include "busbar.h"
#include "document/busbar-text-private.h"

#include <string.h>

G_DEFINE_BOXED_TYPE(BusbarDocument, busbar_document, busbar_document_ref, busbar_document_unref)

/* @text without control, format and private characters; every kind of
 * space and line break becomes one plain space. */
gchar *
busbar_clean_text(
	const gchar *text
){
	g_autofree gchar *valid = g_utf8_make_valid(text != NULL ? text : "", -1);
	GString *out = g_string_new(NULL);
	const gchar *p;

	for (p = valid; *p != '\0'; p = g_utf8_next_char(p))
	{
		gunichar c = g_utf8_get_char(p);

		if (g_unichar_isspace(c))
			g_string_append_c(out, ' ');
		else
			switch (g_unichar_type(c))
			{
			case G_UNICODE_CONTROL:
			case G_UNICODE_FORMAT:
			case G_UNICODE_PRIVATE_USE:
			case G_UNICODE_SURROGATE:
			case G_UNICODE_UNASSIGNED:
			case G_UNICODE_LINE_SEPARATOR:
			case G_UNICODE_PARAGRAPH_SEPARATOR:
				break;
			default:
				g_string_append_unichar(out, c);
			}
	}
	return g_string_free_and_steal(out);
}

static void
cell_free(
	gpointer data
){
	BusbarCell *cell = (BusbarCell *)data;

	g_free(cell->text);
	g_free(cell);
}

static void
row_free(
	gpointer data
){
	BusbarRow *row = (BusbarRow *)data;

	g_free(row->link);
	g_ptr_array_unref(row->cells);
	g_free(row);
}

static void
block_free(
	gpointer data
){
	BusbarBlock *block = (BusbarBlock *)data;

	g_free(block->text);
	g_ptr_array_unref(block->columns);
	g_ptr_array_unref(block->rows);
	g_free(block);
}

/**
 * busbar_document_new:
 * @title: its title
 *
 * Returns: (transfer full): an empty document
 */
BusbarDocument *
busbar_document_new(
	const gchar *title
){
	BusbarDocument *self;

	self = g_new0(BusbarDocument, 1);
	self->ref_count = 1;
	self->title = busbar_clean_text(title);
	self->blocks = g_ptr_array_new_with_free_func(block_free);
	return self;
}

/**
 * busbar_document_ref:
 * @self: a document
 *
 * Returns: (transfer full): @self
 */
BusbarDocument *
busbar_document_ref(
	BusbarDocument *self
){
	g_atomic_int_inc(&self->ref_count);
	return self;
}

/**
 * busbar_document_unref:
 * @self: (transfer full): a document
 */
void
busbar_document_unref(
	BusbarDocument *self
){
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->title);
	g_ptr_array_unref(self->blocks);
	g_free(self);
}

/**
 * busbar_document_add_block: (skip)
 * @self: a document
 * @kind: what it is
 *
 * Returns: (transfer none): the new, empty block
 */
BusbarBlock *
busbar_document_add_block(
	BusbarDocument  *self,
	BusbarBlockKind  kind
){
	BusbarBlock *block;

	block = g_new0(BusbarBlock, 1);
	block->kind = kind;
	block->columns = g_ptr_array_new_with_free_func(g_free);
	block->rows = g_ptr_array_new_with_free_func(row_free);
	g_ptr_array_add(self->blocks, block);
	return block;
}

/**
 * busbar_document_add_heading: (skip)
 * @self: a document
 * @level: 1 or 2
 * @text: the heading
 *
 * Returns: (transfer none): the new block
 */
BusbarBlock *
busbar_document_add_heading(
	BusbarDocument *self,
	guint           level,
	const gchar    *text
){
	BusbarBlock *block = busbar_document_add_block(self, BUSBAR_BLOCK_HEADING);

	block->level = level;
	block->text = busbar_clean_text(text);
	return block;
}

/**
 * busbar_document_add_text: (skip)
 * @self: a document
 * @tone: what it means
 * @text: a paragraph
 *
 * Returns: (transfer none): the new block
 */
BusbarBlock *
busbar_document_add_text(
	BusbarDocument *self,
	BusbarTone      tone,
	const gchar    *text
){
	BusbarBlock *block = busbar_document_add_block(self, BUSBAR_BLOCK_TEXT);

	block->tone = tone;
	block->text = busbar_clean_text(text);
	return block;
}

/**
 * busbar_document_add_table: (skip)
 * @self: a document
 * @columns: the column names with a "|" between them
 *
 * Returns: (transfer none): the new block
 */
BusbarBlock *
busbar_document_add_table(
	BusbarDocument *self,
	const gchar    *columns
){
	BusbarBlock *block = busbar_document_add_block(self, BUSBAR_BLOCK_TABLE);
	g_auto(GStrv) names = g_strsplit(columns, "|", -1);
	guint i;

	for (i = 0; names[i] != NULL; i++)
		g_ptr_array_add(block->columns, g_strdup(names[i]));
	return block;
}

/**
 * busbar_block_add_row: (skip)
 * @self: a block
 * @link: (nullable): the handle of the device it is about
 *
 * Returns: (transfer none): the new row
 */
BusbarRow *
busbar_block_add_row(
	BusbarBlock *self,
	const gchar *link
){
	BusbarRow *row;

	row = g_new0(BusbarRow, 1);
	row->link = g_strdup(link);
	row->cells = g_ptr_array_new_with_free_func(cell_free);
	g_ptr_array_add(self->rows, row);
	return row;
}

/**
 * busbar_row_add_cell: (skip)
 * @self: a row
 * @text: (nullable): what it says
 * @tone: what it means
 *
 * Returns: (transfer none): the new cell
 */
BusbarCell *
busbar_row_add_cell(
	BusbarRow   *self,
	const gchar *text,
	BusbarTone   tone
){
	BusbarCell *cell;

	cell = g_new0(BusbarCell, 1);
	cell->text = busbar_clean_text(text);
	cell->tone = tone;
	cell->meter = -1.0;
	g_ptr_array_add(self->cells, cell);
	return cell;
}

/* ── formats ─────────────────────────────────────────────────────────── */

static const gchar * const format_names[] = { "text", "md", "org", "html", "json", "yaml", "csv" };

/**
 * busbar_format_from_name:
 * @name: a format's name or a file name's ending
 * @format: (out): the format
 *
 * Returns: whether there is one
 */
gboolean
busbar_format_from_name(
	const gchar  *name,
	BusbarFormat *format
){
	static const struct { const gchar *name; BusbarFormat format; } more[] =
	{
		{ "txt", BUSBAR_FORMAT_TEXT }, { "markdown", BUSBAR_FORMAT_MARKDOWN }, { "htm", BUSBAR_FORMAT_HTML },
		{ "yml", BUSBAR_FORMAT_YAML }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(format_names); i++)
		if (g_ascii_strcasecmp(name, format_names[i]) == 0)
		{
			*format = (BusbarFormat)i;
			return TRUE;
		}
	for (i = 0; i < G_N_ELEMENTS(more); i++)
		if (g_ascii_strcasecmp(name, more[i].name) == 0)
		{
			*format = more[i].format;
			return TRUE;
		}
	return FALSE;
}

/**
 * busbar_format_get_name:
 * @format: a format
 *
 * Returns: (transfer none): its name, which is also a file name's ending
 */
const gchar *
busbar_format_get_name(
	BusbarFormat format
){
	return (guint)format < G_N_ELEMENTS(format_names) ? format_names[format] : NULL;
}

/**
 * busbar_block_has_same_columns:
 * @self: a block
 * @other: another one
 *
 * Returns: whether both are tables with the same columns, which are then
 *   sections of one and line up
 */
gboolean
busbar_block_has_same_columns(
	const BusbarBlock *self,
	const BusbarBlock *other
){
	guint i;

	if (self->kind != BUSBAR_BLOCK_TABLE || other->kind != BUSBAR_BLOCK_TABLE || self->columns->len != other->columns->len)
		return FALSE;
	for (i = 0; i < self->columns->len; i++)
		if (strcmp((const gchar *)g_ptr_array_index(self->columns, i), (const gchar *)g_ptr_array_index(other->columns, i)) != 0)
			return FALSE;
	return TRUE;
}

/* ── sorting ─────────────────────────────────────────────────────────── */

/* What a cell that starts with a number is worth, units included: "480
 * Mbps" is less than "5 Gbps", "2 days ago" more than "3 hours ago".
 * FALSE when it is no number. */
static gboolean
parse_amount(
	const gchar *text,
	gdouble     *amount
){
	static const struct
	{
		const gchar *unit;
		gdouble      times;
	} units[] =
	{
		{ "K", 1e3 }, { "M", 1e6 }, { "G", 1e9 }, { "T", 1e12 }, { "minute", 60 }, { "hour", 3600 }, { "day", 86400 }
	};
	gchar *end = NULL;
	guint i;

	if (g_strcmp0(text, "Just now") == 0)
	{
		*amount = 0;
		return TRUE;
	}
	if (!g_ascii_isdigit(*text))
		return FALSE;
	*amount = g_ascii_strtod(text, &end);
	/* a date or a version is text */
	if (*end != '\0' && *end != ' ' && *end != '%')
		return FALSE;
	while (*end == ' ')
		end++;
	for (i = 0; i < G_N_ELEMENTS(units); i++)
		if (g_str_has_prefix(end, units[i].unit))
		{
			*amount *= units[i].times;
			break;
		}
	return TRUE;
}

typedef struct
{
	guint    column;
	gboolean largest_first;
} Order;

static gint
compare_rows(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	const Order *order = (const Order *)user_data;
	const BusbarRow *x = *(const BusbarRow * const *)a;
	const BusbarRow *y = *(const BusbarRow * const *)b;
	const gchar *s = order->column < x->cells->len ? ((const BusbarCell *)g_ptr_array_index(x->cells, order->column))->text : "-";
	const gchar *t = order->column < y->cells->len ? ((const BusbarCell *)g_ptr_array_index(y->cells, order->column))->text : "-";
	gboolean s_empty = *s == '\0' || strcmp(s, "-") == 0;
	gboolean t_empty = *t == '\0' || strcmp(t, "-") == 0;
	gdouble m = 0;
	gdouble n = 0;
	gint result;

	/* what has no value is last either way round */
	if (s_empty || t_empty)
		return (gint)s_empty - (gint)t_empty;
	if (parse_amount(s, &m) && parse_amount(t, &n))
		result = m < n ? -1 : m > n;
	else
	{
		g_autofree gchar *s_key = NULL;
		g_autofree gchar *t_key = NULL;
		g_autofree gchar *s_folded = g_utf8_casefold(s, -1);
		g_autofree gchar *t_folded = g_utf8_casefold(t, -1);

		/* this one knows that x4 comes before x16 */
		s_key = g_utf8_collate_key_for_filename(s_folded, -1);
		t_key = g_utf8_collate_key_for_filename(t_folded, -1);
		result = strcmp(s_key, t_key);
	}
	return order->largest_first ? -result : result;
}

/* Which column of @block is called @name, or -1. */
static gint
find_column(
	const BusbarBlock *block,
	const gchar       *name
){
	guint i;

	for (i = 0; block->kind == BUSBAR_BLOCK_TABLE && i < block->columns->len; i++)
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(block->columns, i), name) == 0)
			return (gint)i;
	return -1;
}

/**
 * busbar_document_sort:
 * @self: a document that nobody else has yet
 * @column: a column's name, with a "-" before it for the largest first
 * @error: return location for an error
 *
 * Sorts the tables that have @column.  Tables that are sections of one
 * become one, without the headings between them.
 *
 * Returns: whether there is such a column, or no table at all
 */
gboolean
busbar_document_sort(
	BusbarDocument  *self,
	const gchar     *column,
	GError         **error
){
	g_autoptr(GString) known = g_string_new(NULL);
	BusbarBlock *first = NULL;
	Order order;
	guint i;
	guint k;

	g_return_val_if_fail(self != NULL && column != NULL, FALSE);

	order.largest_first = *column == '-';
	order.column = 0;
	column += order.largest_first;
	for (i = 0; i < self->blocks->len; i++)
	{
		BusbarBlock *block = (BusbarBlock *)g_ptr_array_index(self->blocks, i);
		gint at = find_column(block, column);

		if (block->kind == BUSBAR_BLOCK_TABLE && known->len == 0)
			for (k = 0; k < block->columns->len; k++)
				g_string_append_printf(known, "%s%s", k > 0 ? ", " : "", (const gchar *)g_ptr_array_index(block->columns, k));
		if (at < 0)
			continue;
		if (first == NULL)
		{
			first = block;
			order.column = (guint)at;
		}
		else if (!busbar_block_has_same_columns(first, block))
			continue;
		/* the section's heading goes first, then all but its rows */
		if (i > 0 && ((const BusbarBlock *)g_ptr_array_index(self->blocks, i - 1))->kind == BUSBAR_BLOCK_HEADING)
			g_ptr_array_remove_index(self->blocks, --i);
		if (block == first)
			continue;
		while (block->rows->len > 0)
			g_ptr_array_add(first->rows, g_ptr_array_steal_index(block->rows, 0));
		g_ptr_array_remove_index(self->blocks, i--);
	}
	if (first != NULL)
		g_ptr_array_sort_with_data(first->rows, compare_rows, &order);
	else if (known->len > 0)
	{
		g_set_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "There is no column \"%s\" here. There are: %s", column, known->str);
		return FALSE;
	}
	return TRUE;
}
