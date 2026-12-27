/* busbar-client.c - what the interactive clients share
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar-client.h"

#include <string.h>

/**
 * client_parse_page:
 * @options: the parsed command line
 * @page: (out): the page its words ask for
 * @device: (out): for the device page, which one, else %NULL
 * @filter: (out): the filter, or %NULL
 *
 * Reads the words as the command line client does: a page and a filter,
 * either of which can be missing.
 *
 * Returns: whether they make sense; if not it was said why
 */
gboolean
client_parse_page(
	const ClientOptions  *options,
	BusbarPage           *page,
	gchar               **device,
	gchar               **filter
){
	gchar **words = options->words;
	g_autofree gchar *rest = NULL;

	*page = BUSBAR_PAGE_SUMMARY;
	*device = NULL;
	*filter = NULL;
	if (words == NULL || words[0] == NULL)
		return TRUE;
	if (busbar_page_from_name(words[0], page))
		words++;
	else if (strchr(words[0], ':') != NULL)
		*page = BUSBAR_PAGE_DEVICES;
	else
	{
		g_printerr("busbar: there is no page \"%s\". Try: busbar --help\n", words[0]);
		return FALSE;
	}
	rest = g_strjoinv(" ", words);
	if (*page == BUSBAR_PAGE_DEVICE)
	{
		*page = BUSBAR_PAGE_DEVICES;
		*device = *rest != '\0' ? g_steal_pointer(&rest) : NULL;
	}
	else if (*rest != '\0')
		*filter = g_steal_pointer(&rest);
	return TRUE;
}
