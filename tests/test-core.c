/* test-core.c - version and error domain
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"

static void
test_version(void)
{
	g_assert_cmpstr(busbar_get_version_string(), ==, BUSBAR_VERSION_STRING);
	g_assert_true(BUSBAR_CHECK_VERSION(0, 0, 1));
	g_assert_false(BUSBAR_CHECK_VERSION(99, 0, 0));
}

static void
test_error(void)
{
	g_assert_cmpstr(g_quark_to_string(BUSBAR_ERROR), ==, "busbar-error-quark");
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/core/version", test_version);
	g_test_add_func("/core/error", test_error);
	return g_test_run();
}
