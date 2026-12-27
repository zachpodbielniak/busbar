/* busbar-render.c - a document as text, Markdown, org, HTML and CSV
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Pure functions.  The document's texts are free of control characters
 * already (busbar-document.c); each renderer escapes what its own format
 * would read as markup.
 */

#include "busbar.h"

#include <string.h>

#define CELL(row, i) ((const BusbarCell *)g_ptr_array_index((row)->cells, (i)))
#define ROW(block, i) ((const BusbarRow *)g_ptr_array_index((block)->rows, (i)))

/* ── text for a terminal ─────────────────────────────────────────────── */

/* The escape sequence that begins a text of @tone. */
static void
start(
	GString     *out,
	BusbarTheme *theme,
	BusbarTone   tone,
	gboolean     is_bold
){
	/* the terminal's own palette, so the text fits any scheme */
	static const gchar * const plain[] = { "", "\033[2m", "\033[36m", "\033[32m", "\033[33m", "\033[31m" };
	static const BusbarColor themed[] =
	{
		BUSBAR_COLOR_WINDOW_FG, BUSBAR_COLOR_DIM, BUSBAR_COLOR_ACCENT, BUSBAR_COLOR_SUCCESS, BUSBAR_COLOR_WARNING,
		BUSBAR_COLOR_ERROR
	};

	if (is_bold)
		g_string_append(out, "\033[1m");
	if (theme != NULL && busbar_theme_get_variant(theme) != BUSBAR_THEME_SYSTEM)
	{
		guint8 r, g, b;

		busbar_theme_get_rgb(theme, themed[tone], &r, &g, &b);
		if (tone != BUSBAR_TONE_NORMAL)
			g_string_append_printf(out, "\033[38;2;%u;%u;%um", r, g, b);
	}
	else
		g_string_append(out, plain[tone]);
}

/**
 * busbar_document_to_text:
 * @self: a document
 * @width: how many columns there are, or 0 for no limit
 * @color: whether to use terminal colours
 * @theme: (nullable): colours to use, or %NULL for the terminal's own
 *
 * Returns: (transfer full): the document for a terminal
 */
gchar *
busbar_document_to_text(
	BusbarDocument *self,
	guint           width,
	gboolean        color,
	BusbarTheme    *theme
){
	g_autoptr(GPtrArray) lines = busbar_document_layout(self, width);
	GString *out = g_string_new(NULL);
	guint i;
	guint k;

	for (i = 0; i < lines->len; i++)
	{
		const BusbarLine *line = (const BusbarLine *)g_ptr_array_index(lines, i);

		for (k = 0; k < line->spans->len; k++)
		{
			const BusbarSpan *span = (const BusbarSpan *)g_ptr_array_index(line->spans, k);

			if (color)
				start(out, theme, span->tone, span->is_bold);
			g_string_append(out, span->text);
			if (color)
				g_string_append(out, "\033[0m");
		}
		/* nobody wants the spaces after a line's last word */
		while (!color && out->len > 0 && out->str[out->len - 1] == ' ')
			g_string_truncate(out, out->len - 1);
		g_string_append_c(out, '\n');
	}
	return g_string_free_and_steal(out);
}

/* ── Markdown and org ────────────────────────────────────────────────── */

/* Markdown reads HTML too, so "<" is escaped like the rest. */
static void
append_markdown(
	GString     *out,
	const gchar *text
){
	const gchar *p;

	for (p = text; *p != '\0'; p++)
	{
		if (strchr("\\`*_[]<>|#~", *p) != NULL)
			g_string_append_c(out, '\\');
		g_string_append_c(out, *p);
	}
}

/* org has no general escape: a zero-width space after a character that
 * would open markup is what its manual says to use, and a "|" in a table
 * is written as an entity. */
static void
append_org(
	GString     *out,
	const gchar *text
){
	const gchar *p;

	for (p = text; *p != '\0'; p++)
	{
		if (*p == '|')
			g_string_append(out, "\\vert{}");
		else
		{
			g_string_append_c(out, *p);
			if (((*p == '[' || *p == '<' || *p == '{') && p[1] == *p) || (strchr("*/_=~+", *p) != NULL &&
			    (p == text || strchr(" -('\"{", p[-1]) != NULL) && p[1] != '\0' && p[1] != ' '))
				g_string_append(out, "\xe2\x80\x8b");
		}
	}
}

typedef void (*AppendFunc)(GString *out, const gchar *text);

static void
append_marked_table(
	GString           *out,
	const BusbarBlock *block,
	AppendFunc         append,
	gboolean           org
){
	guint i;
	guint k;

	for (k = 0; k < block->columns->len; k++)
	{
		g_string_append(out, "| ");
		append(out, (const gchar *)g_ptr_array_index(block->columns, k));
		g_string_append_c(out, ' ');
	}
	g_string_append(out, "|\n|");
	for (k = 0; k < block->columns->len; k++)
		g_string_append(out, org ? (k + 1 < block->columns->len ? "---+" : "---|") : "---|");
	g_string_append_c(out, '\n');
	for (i = 0; i < block->rows->len; i++)
	{
		for (k = 0; k < block->columns->len; k++)
		{
			g_string_append(out, "| ");
			if (k < ROW(block, i)->cells->len)
				append(out, CELL(ROW(block, i), k)->text);
			g_string_append_c(out, ' ');
		}
		g_string_append(out, "|\n");
	}
}

static gchar *
to_marked(
	BusbarDocument *self,
	gboolean        org
){
	AppendFunc append = org ? append_org : append_markdown;
	const gchar *strong = org ? "*" : "**";
	GString *out = g_string_new(NULL);
	guint i;
	guint k;

	if (org)
	{
		g_string_append_printf(out, "#+title: %s\n#+options: ^:nil\n", self->title);
	}
	else
	{
		g_string_append(out, "# ");
		append(out, self->title);
		g_string_append_c(out, '\n');
	}
	for (i = 0; i < self->blocks->len; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(self->blocks, i);

		g_string_append_c(out, '\n');
		switch (block->kind)
		{
		case BUSBAR_BLOCK_HEADING:
			for (k = 0; k < block->level + (org ? 0 : 1); k++)
				g_string_append_c(out, org ? '*' : '#');
			g_string_append_c(out, ' ');
			append(out, block->text);
			g_string_append_c(out, '\n');
			break;
		case BUSBAR_BLOCK_TEXT:
			append(out, block->text);
			g_string_append_c(out, '\n');
			break;
		case BUSBAR_BLOCK_TABLE:
			append_marked_table(out, block, append, org);
			break;
		case BUSBAR_BLOCK_TILES:
			for (k = 0; k < block->rows->len; k++)
			{
				g_string_append(out, "- ");
				append(out, CELL(ROW(block, k), 0)->text);
				g_string_append_c(out, ' ');
				append(out, CELL(ROW(block, k), 1)->text);
				g_string_append_c(out, '\n');
			}
			break;
		case BUSBAR_BLOCK_FACTS:
			for (k = 0; k < block->rows->len; k++)
			{
				g_string_append(out, "- ");
				append(out, CELL(ROW(block, k), 0)->text);
				g_string_append(out, org ? " :: " : ": ");
				append(out, CELL(ROW(block, k), 1)->text);
				g_string_append_c(out, '\n');
			}
			break;
		case BUSBAR_BLOCK_LIST:
			for (k = 0; k < block->rows->len; k++)
			{
				const BusbarRow *row = ROW(block, k);
				gboolean more = row->cells->len > 1;

				g_string_append_printf(out, "- %s", more ? strong : "");
				append(out, CELL(row, 0)->text);
				g_string_append(out, more ? strong : "");
				if (more)
				{
					g_string_append(out, org ? "\n  " : "  \n  ");
					append(out, CELL(row, 1)->text);
				}
				g_string_append_c(out, '\n');
			}
			break;
		default:
			break;
		}
	}
	return g_string_free_and_steal(out);
}

/**
 * busbar_document_to_markdown:
 * @self: a document
 *
 * Returns: (transfer full): the document as Markdown
 */
gchar *
busbar_document_to_markdown(
	BusbarDocument *self
){
	return to_marked(self, FALSE);
}

/**
 * busbar_document_to_org:
 * @self: a document
 *
 * Returns: (transfer full): the document as an org file
 */
gchar *
busbar_document_to_org(
	BusbarDocument *self
){
	return to_marked(self, TRUE);
}

/* ── HTML ────────────────────────────────────────────────────────────── */

static void
append_html(
	GString     *out,
	const gchar *text
){
	g_autofree gchar *safe = g_markup_escape_text(text, -1);

	g_string_append(out, safe);
}

static const gchar *
tone_class(
	BusbarTone tone
){
	static const gchar * const classes[] = { "", "dim", "accent", "good", "warn", "bad" };

	return classes[tone];
}

static void
append_style(
	GString     *out,
	BusbarTheme *theme,
	const gchar *selector
){
	static const struct { const gchar *name; BusbarColor color; } vars[] =
	{
		{ "bg", BUSBAR_COLOR_WINDOW_BG }, { "fg", BUSBAR_COLOR_WINDOW_FG }, { "view", BUSBAR_COLOR_VIEW_BG },
		{ "card", BUSBAR_COLOR_CARD_BG }, { "accent", BUSBAR_COLOR_ACCENT }, { "good", BUSBAR_COLOR_SUCCESS },
		{ "warn", BUSBAR_COLOR_WARNING }, { "bad", BUSBAR_COLOR_ERROR }, { "dim", BUSBAR_COLOR_DIM }
	};
	guint i;

	g_string_append_printf(out, "%s{color-scheme:%s;", selector,
	                       busbar_theme_get_variant(theme) == BUSBAR_THEME_LIGHT ? "light" : "dark");
	for (i = 0; i < G_N_ELEMENTS(vars); i++)
		g_string_append_printf(out, "--%s:%s;", vars[i].name, busbar_theme_get_color(theme, vars[i].color));
	g_string_append(out, "}\n");
}

static const gchar sheet[] =
	"*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.5 system-ui,sans-serif}\n"
	"main{max-width:1100px;margin:0 auto;padding:32px 20px 64px}h1{font-size:1.7rem;margin:0 0 20px}\n"
	"h2{font-size:1.25rem;margin:40px 0 12px;color:var(--accent)}h3{font-size:1.02rem;margin:24px 0 8px}p{margin:8px 0}\n"
	".tiles{display:flex;flex-wrap:wrap;gap:12px;margin:16px 0}.tile{background:var(--card);border-radius:10px;padding:12px 18px;min-width:120px}\n"
	".tile b{display:block;font-size:1.6rem;line-height:1.2;font-variant-numeric:tabular-nums}\n"
	".scroll{overflow-x:auto;background:var(--view);border-radius:10px;margin:10px 0}table{border-collapse:collapse;width:100%}\n"
	"th,td{text-align:left;padding:7px 14px;vertical-align:top}th{color:var(--dim);font-weight:500;font-size:.85rem;white-space:nowrap}\n"
	"tbody tr{border-top:1px solid color-mix(in srgb,var(--fg) 10%,transparent)}td{font-variant-numeric:tabular-nums}\n"
	"dl{display:grid;grid-template-columns:max-content 1fr;gap:4px 20px;margin:10px 0}dt{color:var(--dim)}dd{margin:0;overflow-wrap:anywhere}\n"
	"ul{list-style:none;padding:0;margin:10px 0}li{background:var(--view);border-radius:10px;padding:10px 14px;margin:8px 0}\n"
	"li b{display:block}li b::before{content:\"\";display:inline-block;width:9px;height:9px;border-radius:9px;margin-right:9px;background:currentColor}\n"
	"li span{color:var(--fg)}\n"
	".bar{display:inline-block;width:72px;height:6px;border-radius:3px;margin-left:10px;vertical-align:middle;background:color-mix(in srgb,currentColor 25%,transparent)}\n"
	".bar i{display:block;height:100%;border-radius:3px;background:currentColor}\n"
	".dim{color:var(--dim)}.accent{color:var(--accent)}.good{color:var(--good)}.warn{color:var(--warn)}.bad{color:var(--bad)}\n"
	"@media print{body{background:#fff;color:#000}.scroll,li,.tile{break-inside:avoid}}\n";

/**
 * busbar_document_to_html:
 * @self: a document
 * @theme: (nullable): its colours; %NULL or the system theme follows the
 *   reader's light or dark setting
 *
 * One file with nothing outside it: no script, no font and no picture is
 * loaded from anywhere.
 *
 * Returns: (transfer full): an HTML page
 */
gchar *
busbar_document_to_html(
	BusbarDocument *self,
	BusbarTheme    *theme
){
	GString *out = g_string_new("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
	                            "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>");
	guint i;
	guint k;
	guint c;

	append_html(out, self->title);
	g_string_append(out, "</title>\n<style>\n");
	if (theme != NULL && busbar_theme_get_variant(theme) != BUSBAR_THEME_SYSTEM)
		append_style(out, theme, ":root");
	else
	{
		g_autoptr(BusbarTheme) light = busbar_theme_get_builtin("light");
		g_autoptr(BusbarTheme) dark = busbar_theme_get_builtin("dark");

		append_style(out, light, ":root");
		g_string_append(out, "@media (prefers-color-scheme:dark){");
		append_style(out, dark, ":root");
		g_string_append(out, "}\n");
	}
	g_string_append_printf(out, "%s</style>\n</head>\n<body>\n<main>\n<h1>", sheet);
	append_html(out, self->title);
	g_string_append(out, "</h1>\n");

	for (i = 0; i < self->blocks->len; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(self->blocks, i);

		switch (block->kind)
		{
		case BUSBAR_BLOCK_HEADING:
			g_string_append_printf(out, "<h%u>", block->level + 1);
			append_html(out, block->text);
			g_string_append_printf(out, "</h%u>\n", block->level + 1);
			break;
		case BUSBAR_BLOCK_TEXT:
			g_string_append_printf(out, "<p class=\"%s\">", tone_class(block->tone));
			append_html(out, block->text);
			g_string_append(out, "</p>\n");
			break;
		case BUSBAR_BLOCK_TILES:
			g_string_append(out, "<div class=\"tiles\">\n");
			for (k = 0; k < block->rows->len; k++)
			{
				g_string_append_printf(out, "<div class=\"tile\"><b class=\"%s\">", tone_class(CELL(ROW(block, k), 0)->tone));
				append_html(out, CELL(ROW(block, k), 0)->text);
				g_string_append(out, "</b>");
				append_html(out, CELL(ROW(block, k), 1)->text);
				g_string_append(out, "</div>\n");
			}
			g_string_append(out, "</div>\n");
			break;
		case BUSBAR_BLOCK_FACTS:
			g_string_append(out, "<dl>\n");
			for (k = 0; k < block->rows->len; k++)
			{
				g_string_append(out, "<dt>");
				append_html(out, CELL(ROW(block, k), 0)->text);
				g_string_append_printf(out, "</dt><dd class=\"%s\">", tone_class(CELL(ROW(block, k), 1)->tone));
				append_html(out, CELL(ROW(block, k), 1)->text);
				g_string_append(out, "</dd>\n");
			}
			g_string_append(out, "</dl>\n");
			break;
		case BUSBAR_BLOCK_TABLE:
			g_string_append(out, "<div class=\"scroll\"><table><thead><tr>");
			for (c = 0; c < block->columns->len; c++)
			{
				g_string_append(out, "<th>");
				append_html(out, (const gchar *)g_ptr_array_index(block->columns, c));
				g_string_append(out, "</th>");
			}
			g_string_append(out, "</tr></thead><tbody>\n");
			for (k = 0; k < block->rows->len; k++)
			{
				const BusbarRow *row = ROW(block, k);

				g_string_append(out, "<tr>");
				for (c = 0; c < block->columns->len; c++)
				{
					const BusbarCell *cell = c < row->cells->len ? CELL(row, c) : NULL;

					g_string_append_printf(out, "<td class=\"%s\">", cell != NULL ? tone_class(cell->tone) : "");
					if (cell != NULL)
						append_html(out, cell->text);
					/* a bar only where something is missing: a page of full ones
					 * says nothing */
					if (cell != NULL && cell->meter >= 0.0 && cell->meter < 0.995)
						g_string_append_printf(out, "<i class=\"bar\"><i style=\"width:%d%%\"></i></i>",
						                       MAX((gint)(cell->meter * 100.0 + 0.5), 2));
					g_string_append(out, "</td>");
				}
				g_string_append(out, "</tr>\n");
			}
			g_string_append(out, "</tbody></table></div>\n");
			break;
		case BUSBAR_BLOCK_LIST:
			g_string_append(out, "<ul>\n");
			for (k = 0; k < block->rows->len; k++)
			{
				const BusbarRow *row = ROW(block, k);

				g_string_append_printf(out, "<li><b class=\"%s\"><span>", tone_class(CELL(row, 0)->tone));
				append_html(out, CELL(row, 0)->text);
				g_string_append(out, "</span></b>");
				if (row->cells->len > 1)
					append_html(out, CELL(row, 1)->text);
				g_string_append(out, "</li>\n");
			}
			g_string_append(out, "</ul>\n");
			break;
		default:
			break;
		}
	}
	g_string_append(out, "</main>\n</body>\n</html>\n");
	return g_string_free_and_steal(out);
}

/* ── CSV ─────────────────────────────────────────────────────────────── */

static void
append_csv(
	GString     *out,
	const gchar *text
){
	/* a spreadsheet runs a cell that starts like a formula, and a device
	 * picks its own name; a negative number is left alone */
	gboolean formula = *text == '=' || *text == '+' || *text == '@' || (*text == '-' && !g_ascii_isdigit(text[1]) && text[1] != '\0');
	const gchar *p;

	if (!formula && strpbrk(text, ",\"") == NULL)
	{
		g_string_append(out, text);
		return;
	}
	g_string_append(out, formula ? "\"'" : "\"");
	for (p = text; *p != '\0'; p++)
	{
		if (*p == '"')
			g_string_append_c(out, '"');
		g_string_append_c(out, *p);
	}
	g_string_append_c(out, '"');
}

/**
 * busbar_document_to_csv:
 * @self: a document
 *
 * The document's first table and every other with the same columns, under
 * one header.  The heading each table stood under is its first column.  A
 * document without a table gives its facts as name and value.
 *
 * Returns: (transfer full): CSV
 */
gchar *
busbar_document_to_csv(
	BusbarDocument *self
){
	GString *out = g_string_new(NULL);
	const BusbarBlock *first = NULL;
	const gchar *heading = "";
	guint i;
	guint k;
	guint c;

	for (i = 0; i < self->blocks->len && first == NULL; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(self->blocks, i);

		if (block->kind == BUSBAR_BLOCK_TABLE)
			first = block;
	}
	g_string_append(out, "section");
	for (c = 0; first != NULL && c < first->columns->len; c++)
	{
		g_autofree gchar *name = g_ascii_strdown((const gchar *)g_ptr_array_index(first->columns, c), -1);

		g_string_append_c(out, ',');
		append_csv(out, name);
	}
	g_string_append(out, first == NULL ? ",name,value\n" : "\n");
	for (i = 0; i < self->blocks->len; i++)
	{
		const BusbarBlock *block = (const BusbarBlock *)g_ptr_array_index(self->blocks, i);
		gboolean wanted;

		if (block->kind == BUSBAR_BLOCK_HEADING)
			heading = block->text;
		if (first != NULL)
			wanted = busbar_block_has_same_columns(first, block);
		else
			wanted = block->kind == BUSBAR_BLOCK_FACTS || block->kind == BUSBAR_BLOCK_TILES || block->kind == BUSBAR_BLOCK_LIST;
		for (k = 0; wanted && k < block->rows->len; k++)
		{
			append_csv(out, heading);
			for (c = 0; c < ROW(block, k)->cells->len; c++)
			{
				/* a tile is a number and then what it counts */
				guint at = block->kind == BUSBAR_BLOCK_TILES ? 1 - c : c;

				g_string_append_c(out, ',');
				append_csv(out, CELL(ROW(block, k), at)->text);
			}
			g_string_append_c(out, '\n');
		}
	}
	return g_string_free_and_steal(out);
}
