/* test-rules.c - parsers, rules, themes and renderers, a piece at a time
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-fixture.h"

/* ── parsers: damaged input is normal input ──────────────────────────── */

static const guint8 bos[] =
{
	0x05, 0x0f, 0x2a, 0x00, 0x03,
	0x07, 0x10, 0x02, 0x02, 0x00, 0x00, 0x00,
	0x0a, 0x10, 0x03, 0x00, 0x0e, 0x00, 0x01, 0x0a, 0xff, 0x07,
	0x14, 0x10, 0x0a, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x11, 0x00, 0x00, 0x30, 0x40, 0x0a, 0x00, 0xb0, 0x40, 0x0a, 0x00
};

static void
test_bos(void)
{
	guint i;

	g_assert_cmpuint(busbar_parse_bos(bos, sizeof bos), ==, 10000);
	/* cut anywhere, it reads no further than it is long */
	for (i = 0; i < sizeof bos; i++)
	{
		g_autofree guint8 *cut = i > 0 ? (guint8 *)g_memdup2(bos, i) : NULL;

		g_assert_cmpuint(busbar_parse_bos(cut, i), <=, 10000);
	}
}

static void
test_garbage(void)
{
	guint round;

	g_random_set_seed(1);
	for (round = 0; round < 2000; round++)
	{
		gsize length = (gsize)g_random_int_range(1, 400);
		g_autofree guint8 *data = (guint8 *)g_malloc(length);
		g_autoptr(BusbarFirmwareTable) table = NULL;
		g_autofree gchar *name = NULL;
		gsize i;

		/* small numbers make plausible lengths and types */
		for (i = 0; i < length; i++)
			data[i] = (guint8)g_random_int_range(0, round % 2 == 0 ? 256 : 48);
		if (length > 8 && round % 3 == 0)
			memcpy(data, "\x00\xff\xff\xff\xff\xff\xff\x00", 8);
		(void)busbar_parse_bos(data, length);
		name = busbar_parse_edid_name(data, length);
		table = busbar_parse_smbios(data, length);
	}
}

static void
test_iw(void)
{
	g_autoptr(BusbarNetLink) link = busbar_net_link_new("wlan0");

	busbar_parse_iw_link("Connected to 00:11:22:33:44:55 (on wlan0)\n\tSSID: SECRET\n\tfreq: 5180.0\n\tsignal: -61 dBm\n"
	                     "\trx bitrate: 866.7 MBit/s VHT-MCS 9 80MHz short GI VHT-NSS 2\n"
	                     "\ttx bitrate: 780.0 MBit/s VHT-MCS 8 80MHz VHT-NSS 2\n", link);
	g_assert_cmpint(link->signal_dbm, ==, -61);
	g_assert_cmpuint(link->mbps, ==, 866);
	g_assert_cmpuint(link->channel, ==, 36);
}

/* ── rules ───────────────────────────────────────────────────────────── */

/* A computer with one device in it, for one rule. */
static BusbarDevice *
one_device(
	BusbarSnapshot **snapshot,
	const gchar     *name,
	BusbarKind       kind,
	BusbarBus        bus
){
	BusbarDevice *device = busbar_device_new("x:1", name, kind, bus);

	*snapshot = busbar_snapshot_new();
	device->has_driver = TRUE;
	g_ptr_array_add((*snapshot)->devices, device);
	return device;
}

static void
assert_issue(
	const BusbarSnapshot *snapshot,
	BusbarIssueKind       kind,
	BusbarSeverity        severity,
	const gchar          *words
){
	g_autoptr(GPtrArray) issues = busbar_find_issues(snapshot, NULL, 0);
	const BusbarIssue *issue;

	g_assert_cmpuint(issues->len, ==, 1);
	issue = (const BusbarIssue *)g_ptr_array_index(issues, 0);
	g_assert_cmpint(issue->kind, ==, kind);
	g_assert_cmpint(issue->severity, ==, severity);
	g_assert_nonnull(strstr(issue->title, words));
}

static void
assert_no_issue(
	const BusbarSnapshot *snapshot
){
	g_autoptr(GPtrArray) issues = busbar_find_issues(snapshot, NULL, 0);

	g_assert_cmpuint(issues->len, ==, 0);
}

static void
test_network(void)
{
	g_autoptr(BusbarSnapshot) snapshot = NULL;
	BusbarDevice *card = one_device(&snapshot, "Ethernet card", BUSBAR_KIND_NETWORK, BUSBAR_BUS_NETWORK);

	card->net = busbar_net_link_new("eth0");
	card->net->is_up = TRUE;
	card->net->duplex = 2;
	card->net->mbps = 1000;
	assert_no_issue(snapshot);
	card->net->mbps = 100;
	assert_issue(snapshot, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_WARNING, "100 Mbps of 1 Gbps");
	/* the other end does no more: nothing is broken */
	card->net->partner_mbps = 100;
	assert_issue(snapshot, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_INFO, "100 Mbps of 1 Gbps");
	card->net->partner_mbps = 0;
	card->net->mbps = 1000;
	card->net->max_mbps = 2500;
	assert_issue(snapshot, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_INFO, "1 Gbps of 2.5 Gbps");
	card->net->max_mbps = 1000;
	card->net->duplex = 1;
	assert_issue(snapshot, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_WARNING, "half duplex");
	card->net->duplex = 2;
	card->net->rx_packets = 10000000;
	card->net->rx_errors = 60;
	assert_no_issue(snapshot);
	card->net->rx_errors = 5000;
	assert_issue(snapshot, BUSBAR_ISSUE_NETWORK, BUSBAR_SEVERITY_WARNING, "5000 errors");
	card->net->is_up = FALSE;
	assert_no_issue(snapshot);
}

static void
test_health(void)
{
	g_autoptr(BusbarSnapshot) snapshot = NULL;
	BusbarDevice *drive = one_device(&snapshot, "Drive", BUSBAR_KIND_STORAGE, BUSBAR_BUS_STORAGE);

	drive->health = busbar_health_new();
	assert_no_issue(snapshot);
	drive->health->status = BUSBAR_HEALTH_FAILING;
	assert_issue(snapshot, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_BAD, "failing");
	drive->health->status = BUSBAR_HEALTH_GOOD;
	drive->health->wear_percent = 93;
	assert_issue(snapshot, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_WARNING, "93%");
	drive->health->wear_percent = 5;
	drive->health->temperature_c = 71;
	assert_issue(snapshot, BUSBAR_ISSUE_HEALTH, BUSBAR_SEVERITY_WARNING, "71 °C");
}

static void
test_dropouts(void)
{
	g_autoptr(BusbarSnapshot) snapshot = NULL;
	BusbarDevice *drive = one_device(&snapshot, "Drive", BUSBAR_KIND_STORAGE, BUSBAR_BUS_USB);
	g_autoptr(GPtrArray) events = g_ptr_array_new_with_free_func((GDestroyNotify)busbar_event_free);
	g_autoptr(GPtrArray) issues = NULL;
	gint64 at;

	drive->has_driver = FALSE;
	for (at = 100; at <= 300; at += 100)
		g_ptr_array_add(events, busbar_event_new(at, BUSBAR_EVENT_DROPOUT, drive->handle, "Drive", "USB", NULL));
	g_ptr_array_add(events, busbar_event_new(300, BUSBAR_EVENT_EJECTED, drive->handle, "Drive", "USB", NULL));
	issues = busbar_find_issues(snapshot, events, 200);
	/* the one from before is not counted, and an eject is no dropout */
	g_assert_cmpuint(issues->len, ==, 2);
	g_assert_nonnull(strstr(((const BusbarIssue *)g_ptr_array_index(issues, 0))->title, "2 times"));
}

/* Two hubs in a row that came up slow are one fault. */
static void
test_hubs(void)
{
	g_autoptr(BusbarSnapshot) snapshot = NULL;
	BusbarDevice *outer = one_device(&snapshot, "Hub", BUSBAR_KIND_HUB, BUSBAR_BUS_USB);
	BusbarDevice *inner = busbar_device_new("x:1.1", "Hub", BUSBAR_KIND_HUB, BUSBAR_BUS_USB);
	BusbarPort *port = busbar_port_new("p", "Port", BUSBAR_PORT_USB, BUSBAR_BUS_USB);

	inner->has_driver = TRUE;
	inner->port = g_strdup("p");
	port->parent = g_strdup("x:1");
	busbar_speed_set(&outer->running, BUSBAR_SPEED_USB, 480, 0);
	busbar_speed_set(&outer->capable, BUSBAR_SPEED_USB, 5000, 0);
	inner->running = outer->running;
	inner->capable = outer->capable;
	g_ptr_array_add(snapshot->devices, inner);
	g_ptr_array_add(snapshot->ports, port);
	assert_issue(snapshot, BUSBAR_ISSUE_SPEED, BUSBAR_SEVERITY_WARNING, "480 Mbps of 5 Gbps");
}

/* ── themes ──────────────────────────────────────────────────────────── */

static void
test_themes(void)
{
	g_autoptr(GListModel) themes = busbar_theme_list_builtin();
	g_autoptr(BusbarTheme) css = NULL;
	g_autoptr(BusbarTheme) json = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	guint c;

	g_assert_cmpuint(g_list_model_get_n_items(themes), ==, 13);
	for (i = 0; i < 13; i++)
	{
		g_autoptr(BusbarTheme) theme = (BusbarTheme *)g_list_model_get_item(themes, i);

		for (c = 0; c < BUSBAR_N_COLORS; c++)
			g_assert_cmpuint(strlen(busbar_theme_get_color(theme, (BusbarColor)c)), ==, 7);
	}
	/* a theme file made for lattice */
	css = busbar_theme_new_from_data("mine", "/* lattice-theme: label=\"Mine\" variant=light */\n"
	                                 "@define-color window_bg_color #FFF;\n@define-color lattice_link #0000ff;\n"
	                                 "@define-color other alpha(@x, 0.5);\n", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(busbar_theme_get_label(css), ==, "Mine");
	g_assert_cmpint(busbar_theme_get_variant(css), ==, BUSBAR_THEME_LIGHT);
	g_assert_cmpstr(busbar_theme_get_color(css, BUSBAR_COLOR_WINDOW_BG), ==, "#ffffff");
	g_assert_cmpstr(busbar_theme_get_color(css, BUSBAR_COLOR_LINK), ==, "#0000ff");
	json = busbar_theme_new_from_data("mine", "{\"name\":\"J\",\"colors\":{\"error_color\":\"#ff0000\"}}", &error);
	g_assert_no_error(error);
	g_assert_cmpstr(busbar_theme_get_color(json, BUSBAR_COLOR_ERROR), ==, "#ff0000");
	/* a colour is a colour: nothing else reaches a stylesheet */
	g_assert_null(busbar_theme_new_from_data("bad", "{\"colors\":{\"error_color\":\"red;}</style>\"}}", &error));
	g_assert_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID);
}

/* ── renderers ───────────────────────────────────────────────────────── */

/* What a hostile device could be called. */
#define NASTY "a|b \x1b[31m<script>*x*\xe2\x80\xae\n* head =1+1"

static void
test_escaping(void)
{
	g_autoptr(BusbarDocument) document = busbar_document_new(NASTY);
	g_autofree gchar *text = NULL;
	g_autofree gchar *markdown = NULL;
	g_autofree gchar *org = NULL;
	g_autofree gchar *html = NULL;
	g_autofree gchar *csv = NULL;
	BusbarBlock *table = busbar_document_add_table(document, "Name|Value");
	BusbarRow *row = busbar_block_add_row(table, NULL);

	busbar_row_add_cell(row, NASTY, BUSBAR_TONE_NORMAL);
	busbar_row_add_cell(row, "=cmd|' /C calc'!A0", BUSBAR_TONE_NORMAL);
	text = busbar_document_to_text(document, 80, FALSE, NULL);
	g_assert_null(strchr(text, '\x1b'));
	g_assert_null(strstr(text, "\xe2\x80\xae"));
	markdown = busbar_document_to_markdown(document);
	g_assert_nonnull(strstr(markdown, "a\\|b"));
	g_assert_null(strstr(markdown, " <script"));
	g_assert_nonnull(strstr(markdown, "\\<script\\>"));
	org = busbar_document_to_org(document);
	g_assert_nonnull(strstr(org, "a\\vert{}b"));
	g_assert_null(strstr(org, "\n* head"));
	html = busbar_document_to_html(document, NULL);
	g_assert_null(strstr(html, "<script"));
	csv = busbar_document_to_csv(document);
	g_assert_nonnull(strstr(csv, "\"'=cmd"));
}

static void
test_text_width(void)
{
	g_autoptr(BusbarDocument) document = busbar_document_new("Wide");
	BusbarBlock *table = busbar_document_add_table(document, "Name|Value");
	guint width;

	busbar_row_add_cell(busbar_block_add_row(table, NULL), "キーボードとマウスと長い名前", BUSBAR_TONE_NORMAL);
	busbar_row_add_cell((BusbarRow *)g_ptr_array_index(table->rows, 0), "value", BUSBAR_TONE_NORMAL);
	for (width = 20; width < 60; width++)
	{
		g_autofree gchar *text = busbar_document_to_text(document, width, FALSE, NULL);
		g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
		const gchar *p;
		guint used = 0;

		for (p = lines[1]; *p != '\0'; p = g_utf8_next_char(p))
			used += g_unichar_iswide(g_utf8_get_char(p)) ? 2 : 1;
		g_assert_cmpuint(used, <=, width);
		g_assert_nonnull(strstr(lines[1], "value"));
	}
}

/* What hangs on what, with a loop that no real computer has. */
static void
test_tree(void)
{
	static const gchar * const wiring[][2] =
	{
		{ "usb:hub", NULL }, { "usb:a", "usb:hub" }, { "usb:b", "usb:hub" }, { "usb:c", "usb:b" }, { "usb:x", "usb:y" }, { "usb:y", "usb:x" },
		{ "usb:lost", "usb:gone" }
	};
	g_autoptr(BusbarSnapshot) snapshot = busbar_snapshot_new();
	g_autoptr(BusbarState) state = NULL;
	g_autoptr(BusbarDocument) document = NULL;
	g_autofree gchar *text = NULL;
	BusbarPageOptions options = { "c", NULL, FALSE, FALSE, NULL };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(wiring); i++)
	{
		BusbarDevice *device = busbar_device_new(wiring[i][0], wiring[i][0] + 4, BUSBAR_KIND_OTHER, BUSBAR_BUS_USB);

		device->parent = g_strdup(wiring[i][1]);
		g_ptr_array_add(snapshot->devices, device);
	}
	state = busbar_state_new(snapshot, NULL, NULL);
	document = busbar_page_build(BUSBAR_PAGE_TREE, state, NULL, NULL);
	text = busbar_document_to_text(document, 0, FALSE, NULL);
	g_test_message("%s", text);
	g_assert_nonnull(strstr(text, "\nhub "));
	g_assert_nonnull(strstr(text, "\n├─ a "));
	g_assert_nonnull(strstr(text, "\n└─ b "));
	g_assert_nonnull(strstr(text, "\n   └─ c "));
	/* its hub is not there: it still is */
	g_assert_nonnull(strstr(text, "\nlost "));

	/* a match brings along what it hangs on, and nothing else */
	g_clear_pointer(&document, busbar_document_unref);
	g_clear_pointer(&text, g_free);
	document = busbar_page_build(BUSBAR_PAGE_TREE, state, &options, NULL);
	text = busbar_document_to_text(document, 0, FALSE, NULL);
	g_assert_nonnull(strstr(text, "\n   └─ c "));
	g_assert_null(strstr(text, "─ a "));
}

static void
test_sort(void)
{
	static const gchar * const speeds[] = { "5 Gbps", "-", "480 Mbps", "20 Gbps", "12 Mbps" };
	g_autoptr(BusbarDocument) document = busbar_document_new("x");
	GError *error = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(speeds); i++)
	{
		BusbarBlock *table;
		BusbarRow *row;

		busbar_document_add_heading(document, 2, "section");
		table = busbar_document_add_table(document, "Name|Runs at");
		row = busbar_block_add_row(table, NULL);
		busbar_row_add_cell(row, "d", BUSBAR_TONE_NORMAL);
		busbar_row_add_cell(row, speeds[i], BUSBAR_TONE_NORMAL);
	}
	g_assert_false(busbar_document_sort(document, "size", &error));
	g_assert_error(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID);
	g_clear_error(&error);
	for (i = 0; i < 2; i++)
	{
		static const gchar * const sorted[] = { "12 Mbps", "480 Mbps", "5 Gbps", "20 Gbps" };
		const BusbarBlock *table;
		guint k;

		g_assert_true(busbar_document_sort(document, i == 0 ? "runs at" : "-Runs at", &error));
		g_assert_no_error(error);
		g_assert_cmpuint(document->blocks->len, ==, 1);
		table = (const BusbarBlock *)g_ptr_array_index(document->blocks, 0);
		g_assert_cmpuint(table->rows->len, ==, 5);
		for (k = 0; k < 5; k++)
		{
			const BusbarRow *row = (const BusbarRow *)g_ptr_array_index(table->rows, k);

			/* what has no speed is last both ways */
			g_assert_cmpstr(((const BusbarCell *)g_ptr_array_index(row->cells, 1))->text, ==, k == 4 ? "-" : sorted[i == 0 ? k : 3 - k]);
		}
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/parse/bos", test_bos);
	g_test_add_func("/parse/garbage", test_garbage);
	g_test_add_func("/parse/iw", test_iw);
	g_test_add_func("/rules/network", test_network);
	g_test_add_func("/rules/health", test_health);
	g_test_add_func("/rules/dropouts", test_dropouts);
	g_test_add_func("/rules/hubs", test_hubs);
	g_test_add_func("/themes", test_themes);
	g_test_add_func("/render/escaping", test_escaping);
	g_test_add_func("/render/width", test_text_width);
	g_test_add_func("/rules/tree", test_tree);
	g_test_add_func("/rules/sort", test_sort);
	return g_test_run();
}
