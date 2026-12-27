/* busbar-tui-draw.c - puts the terminal client's state on the screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Reads the state and draws all of it; curses sends only what changed.
 */

#include "busbar-tui-private.h"

#include <curses.h>
#include <string.h>

#define N_TONES     (BUSBAR_TONE_BAD + 1)
#define COLOR_BASE  64	/* the terminal's own first colours are left alone */
#define SIDE_WIDTH  18

/* What is behind a text. */
typedef enum
{
	ON_VIEW,
	ON_SIDE,
	ON_HEADER,
	ON_SELECTION,
	ON_POPOVER,
	ON_ACCENT,
	N_GROUNDS
} Ground;

static gboolean plain;	/* the terminal's own colours, or none at all */

/* ── colours ─────────────────────────────────────────────────────────── */

static gshort
nearest_256(
	guint8 r,
	guint8 g,
	guint8 b
){
	static const gint steps[6] = { 0, 95, 135, 175, 215, 255 };
	gint ri = r < 48 ? 0 : r < 115 ? 1 : (r - 35) / 40;
	gint gi = g < 48 ? 0 : g < 115 ? 1 : (g - 35) / 40;
	gint bi = b < 48 ? 0 : b < 115 ? 1 : (b - 35) / 40;
	gint mean = (r + g + b) / 3;
	gint level = mean > 238 ? 23 : mean < 8 ? 0 : (mean - 8) / 10;
	gint grey = 8 + level * 10;
	gint cube_off = (r - steps[ri]) * (r - steps[ri]) + (g - steps[gi]) * (g - steps[gi]) + (b - steps[bi]) * (b - steps[bi]);
	gint grey_off = (r - grey) * (r - grey) + (g - grey) * (g - grey) + (b - grey) * (b - grey);

	return (gshort)(grey_off < cube_off ? 232 + level : 16 + 36 * ri + 6 * gi + bi);
}

/* The curses number of a theme's colour: exact where the terminal can
 * change its palette, else the nearest it has. */
static gshort
use_color(
	BusbarTheme *theme,
	BusbarColor  color
){
	guint8 r;
	guint8 g;
	guint8 b;
	gshort slot = (gshort)(COLOR_BASE + color);

	busbar_theme_get_rgb(theme, color, &r, &g, &b);
	if (can_change_color() && COLORS >= COLOR_BASE + BUSBAR_N_COLORS)
	{
		init_color(slot, (gshort)(r * 1000 / 255), (gshort)(g * 1000 / 255), (gshort)(b * 1000 / 255));
		return slot;
	}
	return nearest_256(r, g, b);
}

static gint
pair_of(
	Ground     ground,
	BusbarTone tone
){
	return 1 + (gint)ground * N_TONES + (gint)tone;
}

/*
 * busbar_tui_apply_theme:
 * @theme: the theme
 *
 * Makes the colour pairs.  The system theme, and a terminal with few
 * colours, get the terminal's own.
 */
void
busbar_tui_apply_theme(
	BusbarTheme *theme
){
	static const BusbarColor inks[N_TONES] =
	{
		BUSBAR_COLOR_WINDOW_FG, BUSBAR_COLOR_DIM, BUSBAR_COLOR_ACCENT, BUSBAR_COLOR_SUCCESS, BUSBAR_COLOR_WARNING, BUSBAR_COLOR_ERROR
	};
	static const BusbarColor grounds[N_GROUNDS] =
	{
		BUSBAR_COLOR_VIEW_BG, BUSBAR_COLOR_SIDEBAR_BG, BUSBAR_COLOR_HEADER_BG, BUSBAR_COLOR_SELECTION_BG, BUSBAR_COLOR_POPOVER_BG,
		BUSBAR_COLOR_ACCENT_BG
	};
	static const gshort own[N_TONES] = { -1, -1, COLOR_CYAN, COLOR_GREEN, COLOR_YELLOW, COLOR_RED };
	guint g;
	guint t;

	plain = !has_colors() || COLORS < 256 || COLOR_PAIRS <= pair_of(ON_ACCENT, BUSBAR_TONE_BAD) ||
	        busbar_theme_get_variant(theme) == BUSBAR_THEME_SYSTEM;
	if (!has_colors())
		return;
	for (g = 0; g < N_GROUNDS; g++)
		for (t = 0; t < N_TONES; t++)
		{
			gint pair = pair_of((Ground)g, (BusbarTone)t);

			if (pair >= COLOR_PAIRS)
				continue;
			if (plain)
				init_pair((gshort)pair, own[t], -1);
			else if (g == ON_ACCENT)
				init_pair((gshort)pair, use_color(theme, BUSBAR_COLOR_ACCENT_FG), use_color(theme, BUSBAR_COLOR_ACCENT_BG));
			else
				init_pair((gshort)pair, use_color(theme, g == ON_SELECTION && t == BUSBAR_TONE_NORMAL ? BUSBAR_COLOR_SELECTION_FG : inks[t]),
				          use_color(theme, grounds[g]));
		}
	/* every cell again: the palette changed under them */
	clearok(stdscr, TRUE);
}

static chtype
look(
	Ground     ground,
	BusbarTone tone,
	gboolean   is_bold
){
	chtype attributes = is_bold ? A_BOLD : A_NORMAL;

	if (has_colors() && pair_of(ground, tone) < COLOR_PAIRS)
		attributes |= (chtype)COLOR_PAIR(pair_of(ground, tone));
	if (plain)
	{
		if (tone == BUSBAR_TONE_DIM)
			attributes |= A_DIM;
		if (ground == ON_SELECTION || ground == ON_ACCENT || ground == ON_HEADER)
			attributes |= A_REVERSE;
	}
	return attributes;
}

/* ── pieces ──────────────────────────────────────────────────────────── */

static void
fill(
	gint   y,
	gint   x,
	gint   height,
	gint   width,
	Ground ground
){
	gint i;

	for (i = 0; i < height; i++)
		mvhline(y + i, x, (chtype)' ' | look(ground, BUSBAR_TONE_NORMAL, FALSE), width);
}

/* @text at a place, cut to @width.  Returns how many columns it took. */
static gint
put(
	gint         y,
	gint         x,
	gint         width,
	const gchar *text,
	Ground       ground,
	BusbarTone   tone,
	gboolean     is_bold
){
	g_autofree gchar *fitted = NULL;

	if (width <= 0)
		return 0;
	fitted = busbar_text_fit(text, (guint)width, FALSE);
	attrset(look(ground, tone, is_bold));
	mvaddstr(y, x, fitted);
	attrset(A_NORMAL);
	return (gint)busbar_text_get_width(fitted);
}

static void
put_line(
	gint              y,
	gint              x,
	gint              width,
	const BusbarLine *line,
	Ground            ground
){
	gint used = 0;
	guint i;

	for (i = 0; i < line->spans->len; i++)
	{
		const BusbarSpan *span = (const BusbarSpan *)g_ptr_array_index(line->spans, i);

		used += put(y, x + used, width - used, span->text, ground, span->tone, span->is_bold);
	}
}

/* ── parts of the screen ─────────────────────────────────────────────── */

static void
draw_header(
	Tui *tui
){
	const Screen *s = &tui->screen;
	BusbarState *state = busbar_app_get_state(tui->app);
	g_autofree gchar *right = NULL;
	gboolean busy = FALSE;
	guint bad = 0;
	guint warnings = 0;
	guint i;
	gint x;
	gint right_x;

	fill(0, 0, 1, s->width, ON_HEADER);
	x = 1 + put(0, 1, s->width - 1, "busbar", ON_HEADER, BUSBAR_TONE_ACCENT, TRUE);
	if (state == NULL)
		return;
	g_object_get(tui->app, "busy", &busy, NULL);
	for (i = 0; i < state->issues->len; i++)
	{
		BusbarSeverity severity = ((const BusbarIssue *)g_ptr_array_index(state->issues, i))->severity;

		bad += severity == BUSBAR_SEVERITY_BAD;
		warnings += severity == BUSBAR_SEVERITY_WARNING;
	}
	right = g_strdup_printf("%s%s%u bad  %u warning%s", busy ? "scanning  " : "", busbar_app_is_recording(tui->app) ? "recording  " : "",
	                        bad, warnings, warnings == 1 ? "" : "s");
	right_x = MAX(s->width - (gint)busbar_text_get_width(right) - 1, x + 2);
	x += 2;
	x += put(0, x, right_x - x - 2, tui->opened != NULL ? "Device" : busbar_page_get_title(tui->page), ON_HEADER, BUSBAR_TONE_NORMAL, TRUE);
	if (tui->filter != NULL && *tui->filter != '\0')
	{
		g_autofree gchar *filter = g_strdup_printf("  /%s", tui->filter);

		x += put(0, x, right_x - x - 2, filter, ON_HEADER, BUSBAR_TONE_WARNING, FALSE);
	}
	if (tui->sort != NULL)
	{
		g_autofree gchar *sort = g_strdup_printf("  %s by %s", *tui->sort == '-' ? "↓" : "↑", tui->sort + (*tui->sort == '-'));

		(void)put(0, x, right_x - x - 2, sort, ON_HEADER, BUSBAR_TONE_DIM, FALSE);
	}
	(void)put(0, right_x, s->width - right_x, right, ON_HEADER, bad > 0 ? BUSBAR_TONE_BAD : warnings > 0 ? BUSBAR_TONE_WARNING : BUSBAR_TONE_GOOD,
	          FALSE);
}

static void
draw_side(
	Tui *tui
){
	const Screen *s = &tui->screen;
	BusbarState *state = busbar_app_get_state(tui->app);
	gint page = -1;
	gint y = 1;

	fill(1, 0, s->body_height, s->side_width, ON_SIDE);
	while (busbar_tui_next_page(&page, 1) && y <= s->body_height)
	{
		gboolean chosen = page == (gint)tui->page;
		Ground ground = chosen ? ON_ACCENT : ON_SIDE;
		g_autofree gchar *key = y <= 10 ? g_strdup_printf("%d", y % 10) : g_strdup(" ");

		fill(y, 0, 1, s->side_width, ground);
		(void)put(y, 1, 1, key, ground, BUSBAR_TONE_DIM, FALSE);
		(void)put(y, 3, s->side_width - 3, busbar_page_get_title((BusbarPage)page), ground, BUSBAR_TONE_NORMAL, chosen);
		if (page == BUSBAR_PAGE_ISSUES && state != NULL && state->issues->len > 0)
		{
			g_autofree gchar *count = g_strdup_printf("%u", state->issues->len);

			(void)put(y, s->side_width - (gint)strlen(count) - 1, (gint)strlen(count), count, ground, BUSBAR_TONE_WARNING, TRUE);
		}
		y++;
	}
}

static void
draw_body(
	Tui *tui
){
	const Screen *s = &tui->screen;
	gint y;

	fill(1, s->body_x, s->body_height, s->width - s->body_x, ON_VIEW);
	if (tui->lines == NULL)
	{
		(void)put(2, s->body_x + 1, s->body_width - 2, "Reading this computer…", ON_VIEW, BUSBAR_TONE_DIM, FALSE);
		return;
	}
	for (y = 0; y < s->body_height && tui->top + (guint)y < tui->lines->len; y++)
	{
		const BusbarLine *line = (const BusbarLine *)g_ptr_array_index(tui->lines, tui->top + (guint)y);
		gboolean chosen = line->row != 0 && line->row == tui->row;

		if (chosen)
			fill(y + 1, s->body_x, 1, s->body_width, ON_SELECTION);
		put_line(y + 1, s->body_x + 1, s->body_width - 2, line, chosen ? ON_SELECTION : ON_VIEW);
	}
	/* how far down this is */
	if (tui->lines->len > (guint)s->body_height)
	{
		gint size = MAX(s->body_height * s->body_height / (gint)tui->lines->len, 1);
		gint at = (gint)((guint64)tui->top * (guint64)(s->body_height - size) / (tui->lines->len - (guint)s->body_height));

		for (y = 0; y < size && at + y < s->body_height; y++)
			(void)put(at + y + 1, s->body_x + s->body_width - 1, 1, "▐", ON_VIEW, BUSBAR_TONE_DIM, FALSE);
	}
	if (s->detail_width > 0)
	{
		gint x = s->body_x + s->body_width;

		for (y = 0; y < s->body_height; y++)
			(void)put(y + 1, x, 1, "│", ON_VIEW, BUSBAR_TONE_DIM, FALSE);
		for (y = 0; tui->detail != NULL && y < s->body_height && (guint)y < tui->detail->len; y++)
			put_line(y + 1, x + 2, s->detail_width - 3, (const BusbarLine *)g_ptr_array_index(tui->detail, y), ON_VIEW);
	}
}

/* The input, a message, or the keys that matter most. */
static void
draw_footer(
	Tui *tui
){
	const Screen *s = &tui->screen;
	gint y = s->height - 1;
	gint x = 1;
	guint i;

	fill(y, 0, 1, s->width, ON_SIDE);
	if (tui->mode == MODE_INPUT)
	{
		gint room;
		const gchar *text = tui->input->str;

		x += put(y, x, s->width / 2, tui->prompt, ON_SIDE, BUSBAR_TONE_ACCENT, TRUE);
		room = MAX(s->width - x - 1, 1);
		/* the end is where one writes */
		while ((gint)busbar_text_get_width(text) > room)
			text = g_utf8_next_char(text);
		x += put(y, x, room, text, ON_SIDE, BUSBAR_TONE_NORMAL, FALSE);
		move(y, MIN(x, s->width - 1));
		return;
	}
	if (tui->message != NULL)
	{
		(void)put(y, x, s->width - 2, tui->message, ON_SIDE, tui->message_tone, FALSE);
		return;
	}
	x += put(y, x, s->width - x, "?", ON_SIDE, BUSBAR_TONE_ACCENT, TRUE);
	x += put(y, x, s->width - x, " help  ", ON_SIDE, BUSBAR_TONE_DIM, FALSE);
	x += put(y, x, s->width - x, "/", ON_SIDE, BUSBAR_TONE_ACCENT, TRUE);
	x += put(y, x, s->width - x, " filter  ", ON_SIDE, BUSBAR_TONE_DIM, FALSE);
	for (i = 0; i < BUSBAR_N_ACTIONS; i++)
	{
		const Key *key = busbar_tui_get_action_key((BusbarAction)i);
		g_autofree gchar *label = g_ascii_strdown(busbar_action_get_label((BusbarAction)i), -1);

		if (x + 4 + (gint)strlen(label) > s->width)
			break;
		x += put(y, x, s->width - x, key->shown, ON_SIDE, BUSBAR_TONE_ACCENT, TRUE) + 1;
		x += put(y, x, s->width - x, label, ON_SIDE, BUSBAR_TONE_DIM, FALSE) + 2;
	}
}

/* An empty box in the middle.  Returns where its inside begins. */
static void
draw_box(
	const Screen *s,
	const gchar  *title,
	gint         *y,
	gint         *x,
	gint         *height,
	gint         *width
){
	g_autofree gchar *name = g_strdup_printf(" %s ", title);
	gint i;

	*width = CLAMP(*width, 10, MAX(s->width - 4, 10));
	*height = CLAMP(*height, 1, MAX(s->height - 4, 1));
	*y = MAX((s->height - *height - 2) / 2, 0);
	*x = MAX((s->width - *width - 4) / 2, 0);
	fill(*y, *x, *height + 2, *width + 4, ON_POPOVER);
	for (i = 1; i < *width + 3; i++)
	{
		(void)put(*y, *x + i, 1, "─", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
		(void)put(*y + *height + 1, *x + i, 1, "─", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
	}
	for (i = 1; i <= *height; i++)
	{
		(void)put(*y + i, *x, 1, "│", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
		(void)put(*y + i, *x + *width + 3, 1, "│", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
	}
	(void)put(*y, *x, 1, "╭", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
	(void)put(*y, *x + *width + 3, 1, "╮", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
	(void)put(*y + *height + 1, *x, 1, "╰", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
	(void)put(*y + *height + 1, *x + *width + 3, 1, "╯", ON_POPOVER, BUSBAR_TONE_DIM, FALSE);
	(void)put(*y, *x + 2, *width, name, ON_POPOVER, BUSBAR_TONE_ACCENT, TRUE);
	*y += 1;
	*x += 2;
}

static void
draw_menu(
	Tui *tui
){
	gint labels = 0;
	gint notes = 0;
	gint width;
	gint height = (gint)tui->menu->len;
	gint y;
	gint x;
	gint i;

	for (i = 0; i < (gint)tui->menu->len; i++)
	{
		const MenuItem *item = (const MenuItem *)g_ptr_array_index(tui->menu, i);

		labels = MAX(labels, (gint)busbar_text_get_width(item->label));
		notes = MAX(notes, item->note != NULL ? (gint)busbar_text_get_width(item->note) + 2 : 0);
	}
	width = MAX(labels + notes, (gint)busbar_text_get_width(tui->menu_title) + 2);
	draw_box(&tui->screen, tui->menu_title, &y, &x, &height, &width);
	if (tui->menu_index < tui->menu_top)
		tui->menu_top = tui->menu_index;
	if (tui->menu_index >= tui->menu_top + (guint)height)
		tui->menu_top = tui->menu_index - (guint)height + 1;
	for (i = 0; i < height && tui->menu_top + (guint)i < tui->menu->len; i++)
	{
		const MenuItem *item = (const MenuItem *)g_ptr_array_index(tui->menu, tui->menu_top + (guint)i);
		Ground ground = tui->menu_top + (guint)i == tui->menu_index ? ON_ACCENT : ON_POPOVER;

		fill(y + i, x - 1, 1, width + 2, ground);
		(void)put(y + i, x, width, item->label, ground, BUSBAR_TONE_NORMAL, FALSE);
		if (item->note != NULL)
			(void)put(y + i, x + labels + 2, width - labels - 2, item->note, ground, BUSBAR_TONE_DIM, FALSE);
	}
}

static void
draw_help(
	Tui *tui
){
	const Key *keys;
	guint n;
	gint height;
	gint width = 58;
	gint y;
	gint x;
	guint i;

	keys = busbar_tui_get_keys(&n);
	height = (gint)n + BUSBAR_N_ACTIONS + 1;
	draw_box(&tui->screen, "Keys", &y, &x, &height, &width);
	for (i = 0; i < n + 1 + BUSBAR_N_ACTIONS && (gint)i < height; i++)
	{
		const Key *key = i < n ? &keys[i] : i == n ? NULL : busbar_tui_get_action_key((BusbarAction)(i - n - 1));

		if (key == NULL)
			continue;
		(void)put(y + (gint)i, x, 14, key->shown, ON_POPOVER, BUSBAR_TONE_ACCENT, TRUE);
		(void)put(y + (gint)i, x + 15, width - 15, i < n ? key->help : busbar_action_get_label((BusbarAction)(i - n - 1)), ON_POPOVER,
		          BUSBAR_TONE_NORMAL, FALSE);
	}
}

/*
 * busbar_tui_measure:
 * @tui: the client
 *
 * Divides the screen as it is now.
 */
void
busbar_tui_measure(
	Tui *tui
){
	Screen *s = &tui->screen;

	getmaxyx(stdscr, s->height, s->width);
	s->side_width = s->width >= 76 ? SIDE_WIDTH : 0;
	s->body_x = s->side_width;
	s->body_height = MAX(s->height - 2, 1);
	s->detail_width = s->width >= 150 && tui->opened == NULL ? 52 : 0;
	s->body_width = MAX(s->width - s->body_x - s->detail_width, 1);
}

/*
 * busbar_tui_draw:
 * @tui: the client
 *
 * Draws everything.
 */
void
busbar_tui_draw(
	Tui *tui
){
	erase();
	curs_set(tui->mode == MODE_INPUT ? 1 : 0);
	draw_body(tui);
	if (tui->screen.side_width > 0)
		draw_side(tui);
	draw_header(tui);
	if (tui->mode == MODE_MENU)
		draw_menu(tui);
	else if (tui->mode == MODE_HELP)
		draw_help(tui);
	draw_footer(tui);
	refresh();
}
