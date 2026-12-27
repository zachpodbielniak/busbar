/* test-io.c - the threading contract: workers, deadlines, cancellation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "busbar.h"
#include "util/busbar-io-private.h"

#include <string.h>
#include <sys/stat.h>

/* What one operation left behind, filled in by its callback. */
typedef struct
{
	GMainLoop *loop;
	GThread   *thread;
	gpointer   result;
	GError    *error;
	guint      calls;
	guint      beats;
} Outcome;

static void
on_done(
	GObject      *source,
	GAsyncResult *result,
	gpointer      user_data
){
	Outcome *out = (Outcome *)user_data;

	(void)source;
	out->thread = g_thread_self();
	out->result = busbar_io_run_finish(result, &out->error);
	out->calls++;
	g_main_loop_quit(out->loop);
}

static gboolean
on_beat(
	gpointer user_data
){
	((Outcome *)user_data)->beats++;
	return G_SOURCE_CONTINUE;
}

static gboolean
on_quit(
	gpointer user_data
){
	g_main_loop_quit(((Outcome *)user_data)->loop);
	return G_SOURCE_REMOVE;
}

/* A gate a test opens, so a stuck worker can be let go before exit. */
typedef struct
{
	GMutex   lock;
	GCond    cond;
	gboolean open;
	gint     left;	/* atomic: the worker is past the gate */
} Gate;

static gpointer
wait_at_gate(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	Gate *gate = (Gate *)data;

	(void)cancellable;
	(void)error;
	/* deliberately deaf to @cancellable, like a read stuck in the kernel */
	g_mutex_lock(&gate->lock);
	while (!gate->open)
		g_cond_wait(&gate->cond, &gate->lock);
	g_mutex_unlock(&gate->lock);
	g_atomic_int_set(&gate->left, 1);
	return g_strdup("late");
}

static void
open_gate(
	Gate *gate
){
	g_mutex_lock(&gate->lock);
	gate->open = TRUE;
	g_cond_broadcast(&gate->cond);
	g_mutex_unlock(&gate->lock);
}

static gpointer
say_worker(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	(void)data;
	(void)cancellable;
	(void)error;
	return g_strdup(busbar_io_is_worker() ? "worker" : "main");
}

static gpointer
fail(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	(void)data;
	(void)cancellable;
	g_set_error_literal(error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID, "no good");
	return NULL;
}

static void
test_runs_on_a_worker(void)
{
	g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
	Outcome out = { 0 };

	out.loop = loop;
	busbar_io_run_async("test", say_worker, NULL, NULL, g_free, 5000, NULL, on_done, &out);
	g_assert_cmpuint(out.calls, ==, 0);
	g_main_loop_run(loop);
	g_assert_no_error(out.error);
	g_assert_cmpstr((const gchar *)out.result, ==, "worker");
	g_assert_true(out.thread == g_thread_self());
	g_assert_false(busbar_io_is_worker());
	g_free(out.result);
}

static void
test_error_comes_back(void)
{
	g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
	Outcome out = { 0 };

	out.loop = loop;
	busbar_io_run_async("test", fail, NULL, NULL, g_free, 0, NULL, on_done, &out);
	g_main_loop_run(loop);
	g_assert_error(out.error, BUSBAR_ERROR, BUSBAR_ERROR_INVALID);
	g_assert_null(out.result);
	g_clear_error(&out.error);
}

/* A worker that never comes back: answered at the deadline, and the main
 * loop keeps running all the while. */
static void
test_stuck_worker(void)
{
	g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
	Outcome out = { 0 };
	Gate gate;
	guint beat;
	gint64 start;

	memset(&gate, 0, sizeof gate);
	g_mutex_init(&gate.lock);
	g_cond_init(&gate.cond);
	out.loop = loop;
	beat = g_timeout_add(10, on_beat, &out);
	start = g_get_monotonic_time();
	busbar_io_run_async("storage", wait_at_gate, &gate, NULL, g_free, 300, NULL, on_done, &out);
	g_main_loop_run(loop);
	g_assert_error(out.error, BUSBAR_ERROR, BUSBAR_ERROR_TIMED_OUT);
	g_assert_nonnull(strstr(out.error->message, "storage"));
	g_assert_cmpint(g_get_monotonic_time() - start, <, 3 * G_USEC_PER_SEC);
	g_assert_cmpuint(out.beats, >=, 5);
	g_source_remove(beat);

	/* let it go: its late result is freed and nobody is called again */
	open_gate(&gate);
	while (g_atomic_int_get(&gate.left) == 0)
		g_thread_yield();
	g_timeout_add(50, on_quit, &out);
	g_main_loop_run(loop);
	g_assert_cmpuint(out.calls, ==, 1);
	g_clear_error(&out.error);
	g_mutex_clear(&gate.lock);
	g_cond_clear(&gate.cond);
}

static void
test_cancel(void)
{
	g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
	g_autoptr(GCancellable) cancel = g_cancellable_new();
	Outcome out = { 0 };
	Gate gate;

	memset(&gate, 0, sizeof gate);
	g_mutex_init(&gate.lock);
	g_cond_init(&gate.cond);
	out.loop = loop;
	busbar_io_run_async("test", wait_at_gate, &gate, NULL, g_free, 0, cancel, on_done, &out);
	g_cancellable_cancel(cancel);
	g_main_loop_run(loop);
	g_assert_error(out.error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	open_gate(&gate);
	while (g_atomic_int_get(&gate.left) == 0)
		g_thread_yield();
	g_timeout_add(50, on_quit, &out);
	g_main_loop_run(loop);
	g_assert_cmpuint(out.calls, ==, 1);
	g_clear_error(&out.error);
	g_mutex_clear(&gate.lock);
	g_cond_clear(&gate.cond);
}

/* An embedder with a loop of its own is answered there, not on the
 * default context. */
static void
test_private_context(void)
{
	g_autoptr(GMainContext) context = g_main_context_new();
	g_autoptr(GMainLoop) loop = g_main_loop_new(context, FALSE);
	Outcome out = { 0 };
	guint other;

	out.loop = loop;
	other = g_idle_add(on_beat, &out);
	g_main_context_push_thread_default(context);
	busbar_io_run_async("test", say_worker, NULL, NULL, g_free, 5000, NULL, on_done, &out);
	g_main_loop_run(loop);
	g_main_context_pop_thread_default(context);
	g_assert_cmpstr((const gchar *)out.result, ==, "worker");
	g_assert_cmpuint(out.beats, ==, 0);
	g_source_remove(other);
	g_free(out.result);
}

static gpointer
write_and_read(
	gpointer       data,
	GCancellable  *cancellable,
	GError       **error
){
	const gchar *path = (const gchar *)data;

	(void)cancellable;
	if (!busbar_io_write(path, "0123456789", -1, 0600, error))
		return NULL;
	return busbar_io_read(path, 4, NULL, error);
}

static void
test_files(void)
{
	g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
	g_autofree gchar *path = g_build_filename(g_get_tmp_dir(), "a", "b", "file", NULL);
	Outcome out = { 0 };
	struct stat st;

	out.loop = loop;
	busbar_io_run_async("test", write_and_read, path, NULL, g_free, 5000, NULL, on_done, &out);
	g_main_loop_run(loop);
	g_assert_no_error(out.error);
	g_assert_cmpstr((const gchar *)out.result, ==, "0123");
	g_assert_cmpint(stat(path, &st), ==, 0);
	g_assert_cmpint((gint)(st.st_mode & 0777), ==, 0600);
	g_free(out.result);
}

/* The guard itself: a read on the main thread ends the program. */
static void
test_guard(void)
{
	if (g_test_subprocess())
	{
		g_free(busbar_io_read("/dev/null", 1, NULL, NULL));
		return;
	}
	g_test_trap_subprocess(NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
	g_test_trap_assert_failed();
	g_test_trap_assert_stderr("*outside a worker thread*");
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);
	g_test_add_func("/io/worker", test_runs_on_a_worker);
	g_test_add_func("/io/error", test_error_comes_back);
	g_test_add_func("/io/stuck", test_stuck_worker);
	g_test_add_func("/io/cancel", test_cancel);
	g_test_add_func("/io/private-context", test_private_context);
	g_test_add_func("/io/files", test_files);
	g_test_add_func("/io/guard", test_guard);
	return g_test_run();
}
