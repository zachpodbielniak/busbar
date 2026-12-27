/* busbar-output.c - writes a finished text to a file or to stdout
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"
#include "util/busbar-io-private.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

typedef struct
{
	gchar *path;
	gchar *text;
} Output;

static void
output_free(
	gpointer data
){
	Output *output = (Output *)data;

	g_free(output->path);
	g_free(output->text);
	g_free(output);
}

/* On a worker: a pipe whose reader is slow blocks here, not in a client. */
static gpointer
write_output(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const Output *output = (const Output *)data;
	const gchar *p = output->text;
	gsize left = strlen(p);

	(void)cancellable;
	if (output->path != NULL)
		return GINT_TO_POINTER(busbar_io_write(output->path, output->text, -1, 0644, error));
	while (left > 0)
	{
		gssize n = write(STDOUT_FILENO, p, left);

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
		{
			g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "The output could not be written: %s", g_strerror(errno));
			return NULL;
		}
		p += n;
		left -= (gsize)n;
	}
	return GINT_TO_POINTER(TRUE);
}

/**
 * busbar_output_write_async:
 * @path: (nullable): a file to put @text in, or %NULL for stdout
 * @text: what to write
 * @cancellable: (nullable): stops waiting for it
 * @callback: called when it is written
 * @user_data: for @callback
 *
 * Writes a report or a page.  A file is replaced as a whole or not at all.
 */
void
busbar_output_write_async(
	const gchar         *path,
	const gchar         *text,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	Output *output;

	g_return_if_fail(text != NULL);

	output = g_new0(Output, 1);
	output->path = g_strdup(path);
	output->text = g_strdup(text);
	busbar_io_run_async("Writing", write_output, output, output_free, NULL, 0, cancellable, callback, user_data);
}

/**
 * busbar_output_write_finish:
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: whether everything was written
 */
gboolean
busbar_output_write_finish(
	GAsyncResult  *result,
	GError       **error
){
	return GPOINTER_TO_INT(busbar_io_run_finish(result, error));
}
