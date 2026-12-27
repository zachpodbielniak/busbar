/* test-probe.c - a whole scan of an invented computer, and what is made of it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-fixture.h"

static BusbarSnapshot *machine;
static BusbarState *state;

static const BusbarDevice *
find(
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	const BusbarDevice *device = busbar_snapshot_find_device(machine, name, &error);

	g_assert_no_error(error);
	return device;
}

static void
assert_speed(
	const BusbarSpeed *speed,
	const gchar       *expected
){
	g_autofree gchar *text = busbar_speed_to_string(speed);

	g_assert_cmpstr(text, ==, expected);
}

static void
test_usb(void)
{
	const BusbarDevice *disk = find("Fast");

	/* came up at USB 2; its own descriptor says 10 Gbps */
	assert_speed(&disk->running, "480 Mbps");
	assert_speed(&disk->capable, "10 Gbps");
	g_assert_cmpint(disk->limit, ==, BUSBAR_LIMIT_CABLE);
	g_assert_cmpint(disk->kind, ==, BUSBAR_KIND_STORAGE);
	g_assert_cmpint(disk->lanes_from, ==, BUSBAR_LANES_CHIPSET);
	g_assert_true(disk->has_driver);
	g_assert_cmpstr(disk->driver, ==, "uas");
}

static void
test_ports(void)
{
	const BusbarPort *used = busbar_snapshot_get_port(machine, "usb:usb2:1");
	const BusbarPort *empty = busbar_snapshot_get_port(machine, "usb:usb2:2");
	guint count = 0;
	guint i;

	/* the two halves of a socket are one port, at the faster speed */
	g_assert_nonnull(used);
	g_assert_nonnull(empty);
	g_assert_false(used->is_free);
	g_assert_true(empty->is_free);
	assert_speed(&empty->capable, "10 Gbps");
	/* and one that is not wired to a socket is not listed */
	for (i = 0; i < machine->ports->len; i++)
		count += ((const BusbarPort *)g_ptr_array_index(machine->ports, i))->bus == BUSBAR_BUS_USB;
	g_assert_cmpuint(count, ==, 2);
}

static void
test_pci(void)
{
	const BusbarDevice *card = find("4090");
	const BusbarDevice *drive = find("Test NVMe");

	assert_speed(&card->running, "PCIe 4.0 x4");
	assert_speed(&card->capable, "PCIe 4.0 x16");
	g_assert_cmpint(card->limit, ==, BUSBAR_LIMIT_PORT);
	g_assert_cmpint(card->lanes_from, ==, BUSBAR_LANES_CPU);
	g_assert_cmpstr(card->maker, ==, "NVIDIA");
	assert_speed(&drive->running, "PCIe 4.0 x4");
	g_assert_false(busbar_device_is_slow(drive));
	g_assert_cmpint(drive->lanes_from, ==, BUSBAR_LANES_CHIPSET);
	g_assert_cmpuint(drive->size_bytes, ==, G_GUINT64_CONSTANT(1953525168) * 512);
}

static void
test_memory(void)
{
	const BusbarDevice *module = find("DDR4");
	g_autoptr(GPtrArray) notes = busbar_device_get_notes(module);

	assert_speed(&module->running, "2133 MT/s");
	/* the part number gives the kit's real speed away */
	g_assert_cmpuint(notes->len, ==, 1);
	g_assert_nonnull(strstr((const gchar *)g_ptr_array_index(notes, 0), "3200 MT/s"));
}

static void
test_board(void)
{
	g_assert_nonnull(machine->board);
	g_assert_cmpstr(machine->board->model, ==, "Z790 PRO");
	g_assert_false(machine->board->is_portable);
}

static void
test_issues(void)
{
	guint i;

	g_assert_cmpuint(state->issues->len, ==, 2);
	for (i = 0; i < state->issues->len; i++)
	{
		const BusbarIssue *issue = (const BusbarIssue *)g_ptr_array_index(state->issues, i);

		g_assert_cmpint(issue->kind, ==, BUSBAR_ISSUE_SPEED);
		g_assert_cmpint(issue->severity, ==, BUSBAR_SEVERITY_WARNING);
	}
}

/* Every page in every format: no private value without being asked, and
 * no markup out of a device's name. */
static void
test_formats(void)
{
	guint format;
	guint page;

	for (format = BUSBAR_FORMAT_TEXT; format <= BUSBAR_FORMAT_CSV; format++)
	{
		BusbarRenderOptions render = { BUSBAR_FORMAT_TEXT, 0, TRUE, NULL };
		BusbarPageOptions options = { NULL, "Fast", TRUE, FALSE, NULL };
		g_autofree gchar *report = NULL;

		render.format = (BusbarFormat)format;
		for (page = 0; page < BUSBAR_N_PAGES; page++)
		{
			g_autoptr(GError) error = NULL;
			g_autofree gchar *text = busbar_page_render((BusbarPage)page, state, &options, &render, &error);
			g_autofree gchar *with_ids = NULL;

			g_assert_no_error(error);
			g_assert_true(g_utf8_validate(text, -1, NULL));
			g_assert_cmpuint(strlen(text), >, 0);
			g_assert_null(strstr(text, "SECRET"));
			if (format == BUSBAR_FORMAT_HTML || format == BUSBAR_FORMAT_MARKDOWN)
				g_assert_null(strstr(text, "<b>Disk"));
			if (page != BUSBAR_PAGE_DEVICE)
				continue;
			options.show_ids = TRUE;
			with_ids = busbar_page_render((BusbarPage)page, state, &options, &render, &error);
			options.show_ids = FALSE;
			g_assert_nonnull(strstr(with_ids, "SECRET-USB"));
		}
		report = busbar_report_render(state, &options, &render);
		g_assert_null(strstr(report, "SECRET"));
		g_assert_nonnull(strstr(report, "4090"));
	}
}

/* A page is built for a filter, and a filter cannot be used to guess what
 * is hidden. */
static void
test_filter(void)
{
	static const struct { const gchar *filter; guint expected; } cases[] =
	{
		{ "bus:usb", 1 }, { "is:slow", 2 }, { "is:slow bus:pcie", 1 }, { "speed:<1g", 1 }, { "speed:>=1g -kind:graphics", 1 },
		{ "vendor:samsung bus:usb", 1 }, { "vendor:04e8", 1 }, { "-is:slow bus:usb", 0 }, { "secret-usb", 0 }, { "is:problem", 0 },
		{ "is:nonsense", 0 }, { "fast disk", 1 }
	};
	guint c;
	guint i;

	for (c = 0; c < G_N_ELEMENTS(cases); c++)
	{
		g_autoptr(BusbarQuery) query = busbar_query_new(cases[c].filter);
		guint count = 0;

		for (i = 0; i < machine->devices->len; i++)
		{
			const BusbarDevice *device = (const BusbarDevice *)g_ptr_array_index(machine->devices, i);

			count += !device->is_hidden && device->bus != BUSBAR_BUS_MEMORY && device->bus != BUSBAR_BUS_SYSTEM &&
			         busbar_query_matches_device(query, machine, device);
		}
		if (count != cases[c].expected)
			g_error("\"%s\" matched %u devices, not %u", cases[c].filter, count, cases[c].expected);
	}
}

static void
test_find(void)
{
	g_autoptr(GError) none = NULL;
	g_autoptr(GError) many = NULL;

	g_assert_null(busbar_snapshot_find_device(machine, "no such thing", &none));
	g_assert_error(none, BUSBAR_ERROR, BUSBAR_ERROR_NOT_FOUND);
	g_assert_null(busbar_snapshot_find_device(machine, "e", &many));
	g_assert_error(many, BUSBAR_ERROR, BUSBAR_ERROR_AMBIGUOUS);
}

/* An empty computer is a short answer, not a crash. */
static void
test_empty(void)
{
	g_autofree gchar *root = g_dir_make_tmp("busbar-empty.XXXXXX", NULL);
	g_autoptr(BusbarSnapshot) empty = fixture_scan(root);
	g_autoptr(BusbarState) nothing = busbar_state_new(empty, NULL, NULL);
	guint page;

	for (page = 0; page < BUSBAR_N_PAGES; page++)
	{
		g_autoptr(BusbarDocument) document = page != BUSBAR_PAGE_DEVICE ? busbar_page_build((BusbarPage)page, nothing, NULL, NULL) : NULL;

		g_assert_true(page == BUSBAR_PAGE_DEVICE || document->blocks->len > 0);
	}
	fixture_remove(root);
}

/* One stuck collector delays nothing but itself, and the main loop keeps
 * turning meanwhile. */
static GMutex gate_lock;
static GCond gate_cond;
static gboolean gate_open;

static void
stuck_collector(
	BusbarSource *source,
	BusbarPart   *part
){
	(void)source;
	(void)part;
	g_mutex_lock(&gate_lock);
	while (!gate_open)
		g_cond_wait(&gate_cond, &gate_lock);
	g_mutex_unlock(&gate_lock);
}

static gboolean
on_beat(
	gpointer user_data
){
	(*(guint *)user_data)++;
	return G_SOURCE_CONTINUE;
}

static void
test_stuck(void)
{
	g_autofree gchar *root = fixture_build("desktop.tree");
	g_autoptr(BusbarProbe) probe = busbar_probe_new(root);
	g_autoptr(BusbarSnapshot) snapshot = NULL;
	guint beats = 0;
	guint timer;
	guint i;
	gboolean noted = FALSE;

	g_object_set(probe, "timeout", 300, NULL);
	busbar_probe_add_collector(probe, "Stuck", stuck_collector);
	timer = g_timeout_add(10, on_beat, &beats);
	busbar_probe_scan_async(probe, NULL, fixture_on_scanned, &snapshot);
	while (snapshot == NULL)
		g_main_context_iteration(NULL, TRUE);
	g_source_remove(timer);
	g_assert_cmpuint(beats, >=, 10);
	g_assert_cmpuint(snapshot->devices->len, ==, machine->devices->len);
	for (i = 0; i < snapshot->notes->len; i++)
		noted |= strstr((const gchar *)g_ptr_array_index(snapshot->notes, i), "Stuck") != NULL;
	g_assert_true(noted);

	g_mutex_lock(&gate_lock);
	gate_open = TRUE;
	g_cond_broadcast(&gate_cond);
	g_mutex_unlock(&gate_lock);
	fixture_remove(root);
}

int
main(
	int    argc,
	char **argv
){
	g_autofree gchar *root = NULL;
	int status;

	g_test_init(&argc, &argv, NULL);
	root = fixture_build("desktop.tree");
	machine = fixture_scan(root);
	state = busbar_state_new(machine, NULL, NULL);
	g_test_add_func("/probe/usb", test_usb);
	g_test_add_func("/probe/ports", test_ports);
	g_test_add_func("/probe/pci", test_pci);
	g_test_add_func("/probe/memory", test_memory);
	g_test_add_func("/probe/board", test_board);
	g_test_add_func("/probe/issues", test_issues);
	g_test_add_func("/probe/formats", test_formats);
	g_test_add_func("/probe/filter", test_filter);
	g_test_add_func("/probe/find", test_find);
	g_test_add_func("/probe/empty", test_empty);
	g_test_add_func("/probe/stuck", test_stuck);
	status = g_test_run();
	busbar_state_unref(state);
	busbar_snapshot_unref(machine);
	fixture_remove(root);
	return status;
}
