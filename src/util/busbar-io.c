/* busbar-io.c - worker threads, and file access that only works on them
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * GTask's own thread pool is not used.  A read from a broken device can
 * sleep in the kernel where nothing can wake it, and a few of those would
 * fill a shared pool and stop every other operation in the program.  Here
 * each piece of work has a thread of its own, and a deadline after which
 * the caller gets its answer whether the thread came back or not.
 */

#include "busbar.h"
#include "util/busbar-io-private.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>

/* set, in a thread busbar_io_run_async() started, to a non-NULL value */
static GPrivate worker_mark;

/*
 * IoJob:
 *
 * One piece of work, shared by the thread and the context that asked.
 * Whichever is last to let go frees it, so a thread that comes back long
 * after its deadline finds valid memory and nobody waiting.
 */
typedef struct
{
	gint            refs;         /* atomic */
	BusbarIoFunc    func;
	gpointer        data;
	GDestroyNotify  data_free;
	GDestroyNotify  result_free;
	GCancellable   *work_cancel;  /* cancelled at the deadline too */
	GMainContext   *context;
	gchar          *name;

	/* owned by the context that asked */
	GTask          *task;         /* NULL once it was answered */
	GSource        *deadline;
	GCancellable   *caller_cancel;
	GSource        *cancel_source;

	/* written by the thread before it posts its idle source */
	gpointer        result;
	GError         *error;
} IoJob;

static void
io_job_unref(
	gpointer data
){
	IoJob *job;

	job = (IoJob *)data;
	if (!g_atomic_int_dec_and_test(&job->refs))
		return;
	if (job->result != NULL && job->result_free != NULL)
		job->result_free(job->result);
	if (job->data_free != NULL)
		job->data_free(job->data);
	g_clear_error(&job->error);
	g_clear_object(&job->work_cancel);
	g_clear_object(&job->caller_cancel);
	g_main_context_unref(job->context);
	g_free(job->name);
	g_free(job);
}

static IoJob *
io_job_ref(
	IoJob *job
){
	g_atomic_int_inc(&job->refs);
	return job;
}

static void
clear_source(
	GSource **source
){
	if (*source == NULL)
		return;
	g_source_destroy(*source);
	g_clear_pointer(source, g_source_unref);
}

/* Ends the waiting: the task is taken, so exactly one answer is given. */
static GTask *
io_job_take_task(
	IoJob *job
){
	clear_source(&job->deadline);
	clear_source(&job->cancel_source);
	return (GTask *)g_steal_pointer(&job->task);
}

static gboolean
on_thread_done(
	gpointer user_data
){
	g_autoptr(GTask) task = NULL;
	IoJob *job;

	job = (IoJob *)user_data;
	task = io_job_take_task(job);
	if (task == NULL)
		return G_SOURCE_REMOVE;	/* too late: the deadline answered */
	if (job->error != NULL)
		g_task_return_error(task, (GError *)g_steal_pointer(&job->error));
	else
		g_task_return_pointer(task, g_steal_pointer(&job->result), job->result_free);
	return G_SOURCE_REMOVE;
}

static gboolean
on_deadline(
	gpointer user_data
){
	g_autoptr(GTask) task = NULL;
	IoJob *job;

	job = (IoJob *)user_data;
	g_cancellable_cancel(job->work_cancel);
	task = io_job_take_task(job);
	if (task != NULL)
		g_task_return_new_error(task, BUSBAR_ERROR, BUSBAR_ERROR_TIMED_OUT,
		                        "%s did not answer in time", job->name);
	return G_SOURCE_REMOVE;
}

static gboolean
on_cancelled(
	GCancellable *cancellable,
	gpointer      user_data
){
	g_autoptr(GTask) task = NULL;
	IoJob *job;

	(void)cancellable;
	job = (IoJob *)user_data;
	g_cancellable_cancel(job->work_cancel);
	task = io_job_take_task(job);
	if (task != NULL)
		g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_CANCELLED, "%s was cancelled", job->name);
	return G_SOURCE_REMOVE;
}

static gpointer
io_thread(
	gpointer user_data
){
	g_autoptr(GSource) idle = NULL;
	IoJob *job;

	job = (IoJob *)user_data;
	g_private_set(&worker_mark, GINT_TO_POINTER(1));
	job->result = job->func(job->data, job->work_cancel, &job->error);

	/* The thread's reference moves to the idle source. */
	idle = g_idle_source_new();
	g_source_set_priority(idle, G_PRIORITY_DEFAULT);
	g_source_set_callback(idle, on_thread_done, job, io_job_unref);
	g_source_attach(idle, job->context);
	return NULL;
}

/*
 * busbar_io_run_async:
 * @name: what the work is, for messages ("storage")
 * @func: the work
 * @data: for @func, which owns it until it returns
 * @data_free: (nullable): frees @data
 * @result_free: (nullable): frees a result nobody took
 * @timeout_ms: how long to wait, or 0 for no deadline
 * @cancellable: (nullable): gives up waiting, and tells the work to stop
 * @callback: called on the thread-default context of the caller
 * @user_data: for @callback
 *
 * Runs @func on a thread of its own.  At the deadline the caller is
 * answered with %BUSBAR_ERROR_TIMED_OUT even when the thread is stuck.
 */
void
busbar_io_run_async(
	const gchar         *name,
	BusbarIoFunc         func,
	gpointer             data,
	GDestroyNotify       data_free,
	GDestroyNotify       result_free,
	guint                timeout_ms,
	GCancellable        *cancellable,
	GAsyncReadyCallback  callback,
	gpointer             user_data
){
	g_autoptr(GError) error = NULL;
	GThread *thread;
	IoJob *job;

	g_return_if_fail(name != NULL);
	g_return_if_fail(func != NULL);

	job = g_new0(IoJob, 1);
	job->refs = 1;
	job->func = func;
	job->data = data;
	job->data_free = data_free;
	job->result_free = result_free;
	job->name = g_strdup(name);
	job->context = g_main_context_ref_thread_default();
	job->work_cancel = g_cancellable_new();
	/* no cancellable on the task: this file decides which answer wins */
	job->task = g_task_new(NULL, NULL, callback, user_data);
	g_task_set_source_tag(job->task, (gpointer)busbar_io_run_async);
	g_task_set_static_name(job->task, "busbar-io");

	if (timeout_ms > 0)
	{
		job->deadline = g_timeout_source_new(timeout_ms);
		g_source_set_callback(job->deadline, on_deadline, io_job_ref(job), io_job_unref);
		g_source_attach(job->deadline, job->context);
	}
	if (cancellable != NULL)
	{
		job->caller_cancel = (GCancellable *)g_object_ref(cancellable);
		job->cancel_source = g_cancellable_source_new(cancellable);
		g_source_set_callback(job->cancel_source, G_SOURCE_FUNC(on_cancelled), io_job_ref(job), io_job_unref);
		g_source_attach(job->cancel_source, job->context);
	}

	thread = g_thread_try_new("busbar-io", io_thread, io_job_ref(job), &error);
	if (thread == NULL)
	{
		g_autoptr(GTask) task = io_job_take_task(job);

		io_job_unref(job);	/* the reference the thread would have had */
		g_task_return_new_error(task, BUSBAR_ERROR, BUSBAR_ERROR_FAILED,
		                        "Cannot start a thread for %s: %s", name, error->message);
	}
	else
		g_thread_unref(thread);
	io_job_unref(job);
}

/*
 * busbar_io_run_finish:
 * @result: what the callback was given
 * @error: return location for an error
 *
 * Returns: (transfer full) (nullable): what the work returned
 */
gpointer
busbar_io_run_finish(
	GAsyncResult  *result,
	GError       **error
){
	g_return_val_if_fail(g_task_is_valid(result, NULL), NULL);
	g_return_val_if_fail(g_async_result_is_tagged(result, (gpointer)busbar_io_run_async), NULL);

	return g_task_propagate_pointer(G_TASK(result), error);
}

/* busbar_io_is_worker: whether this thread is one that may block. */
gboolean
busbar_io_is_worker(void)
{
	return g_private_get(&worker_mark) != NULL;
}

/*
 * busbar_io_assert_worker:
 * @what: the call about to be made
 *
 * Aborts unless the calling thread may block.
 */
void
busbar_io_assert_worker(
	const gchar *what
){
	if (!busbar_io_is_worker())
		g_error("%s can block and was called outside a worker thread", what);
}

/*
 * busbar_io_read:
 * @path: a file
 * @max_bytes: the most that is read; the rest is left out
 * @length: (out) (optional): how many bytes were read
 * @error: return location for an error
 *
 * Reads a file, on a worker.  Opened without blocking, so a FIFO put in a
 * file's place cannot hold the thread at open(); what is read is always
 * followed by a NUL byte.
 *
 * Returns: (transfer full) (nullable): the contents
 */
gchar *
busbar_io_read(
	const gchar  *path,
	gsize         max_bytes,
	gsize        *length,
	GError      **error
){
	g_autoptr(GByteArray) bytes = NULL;
	guint8 buffer[4096];
	gint saved;
	gint fd;

	busbar_io_assert_worker("busbar_io_read()");
	g_return_val_if_fail(path != NULL, NULL);

	fd = g_open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK, 0);
	if (fd < 0)
	{
		saved = errno;
		g_set_error(error, G_FILE_ERROR, (gint)g_file_error_from_errno(saved),
		            "Cannot read %s: %s", path, g_strerror(saved));
		return NULL;
	}

	bytes = g_byte_array_new();
	while (bytes->len < max_bytes)
	{
		gssize got;

		got = read(fd, buffer, MIN(sizeof buffer, max_bytes - bytes->len));
		if (got < 0 && errno == EINTR)
			continue;
		if (got < 0)
		{
			saved = errno;
			close(fd);
			g_set_error(error, G_FILE_ERROR, (gint)g_file_error_from_errno(saved),
			            "Cannot read %s: %s", path, g_strerror(saved));
			return NULL;
		}
		if (got == 0)
			break;
		g_byte_array_append(bytes, buffer, (guint)got);
	}
	close(fd);

	if (length != NULL)
		*length = bytes->len;
	g_byte_array_append(bytes, (const guint8 *)"", 1);
	return (gchar *)g_byte_array_free((GByteArray *)g_steal_pointer(&bytes), FALSE);
}

/*
 * busbar_io_make_folder:
 * @path: a folder
 * @error: return location for an error
 *
 * Makes @path and what is above it, for the user alone.
 *
 * Returns: whether it is there now
 */
gboolean
busbar_io_make_folder(
	const gchar  *path,
	GError      **error
){
	gint saved;

	busbar_io_assert_worker("busbar_io_make_folder()");
	if (g_mkdir_with_parents(path, 0700) == 0)
		return TRUE;
	saved = errno;
	g_set_error(error, G_FILE_ERROR, (gint)g_file_error_from_errno(saved),
	            "Cannot make the directory %s: %s", path, g_strerror(saved));
	return FALSE;
}

/*
 * busbar_io_write:
 * @path: a file; its directory is made when it is missing
 * @contents: what to write
 * @length: its length, or -1 when it ends with a NUL byte
 * @mode: the permissions of a new file
 * @error: return location for an error
 *
 * Replaces a file, on a worker: a reader sees the old contents or the new
 * ones, never half of them.
 *
 * Returns: whether it was written
 */
gboolean
busbar_io_write(
	const gchar  *path,
	const gchar  *contents,
	gssize        length,
	gint          mode,
	GError      **error
){
	g_autofree gchar *dir = NULL;

	busbar_io_assert_worker("busbar_io_write()");
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(contents != NULL, FALSE);

	dir = g_path_get_dirname(path);
	if (!busbar_io_make_folder(dir, error))
		return FALSE;
	return g_file_set_contents_full(path, contents, length,
	                                G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE,
	                                mode, error);
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

/*
 * busbar_io_list:
 * @path: a folder
 *
 * Returns: (transfer full) (element-type utf8): the names in it, sorted;
 *   empty when it is missing
 */
GPtrArray *
busbar_io_list(
	const gchar *path
){
	GPtrArray *names;
	const gchar *name;
	GDir *dir;

	busbar_io_assert_worker("busbar_io_list");
	names = g_ptr_array_new_with_free_func(g_free);
	dir = g_dir_open(path, 0, NULL);
	if (dir == NULL)
		return names;
	while ((name = g_dir_read_name(dir)) != NULL)
		g_ptr_array_add(names, g_strdup(name));
	g_dir_close(dir);
	g_ptr_array_sort(names, compare_names);
	return names;
}
