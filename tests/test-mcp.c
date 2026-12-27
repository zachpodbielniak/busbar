/* test-mcp.c - asks `busbar mcp` the way an AI agent does
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The requests are written by hand, so that mcp-glib does not only agree
 * with itself.
 */

#include "busbar-fixture.h"

#include <json-glib/json-glib.h>
#include <sys/wait.h>

static gchar *root;

/* One `busbar mcp`, and the pipes to it. */
typedef struct
{
	GSubprocess       *process;
	GOutputStream     *in;	/* its stdin; not owned */
	GDataInputStream  *out;
	gint64             id;
} Agent;

static void
agent_send(
	Agent       *agent,
	const gchar *line
){
	g_autoptr(GError) error = NULL;

	g_assert_true(g_output_stream_write_all(agent->in, line, strlen(line), NULL, NULL, &error));
	g_assert_true(g_output_stream_write_all(agent->in, "\n", 1, NULL, NULL, &error));
	g_assert_true(g_output_stream_flush(agent->in, NULL, &error));
}

/* Sends a request and waits for its answer, past any notification. */
static JsonObject *
agent_ask(
	Agent       *agent,
	const gchar *method,
	const gchar *params
){
	g_autofree gchar *request = g_strdup_printf("{\"jsonrpc\":\"2.0\",\"id\":%" G_GINT64_FORMAT ",\"method\":\"%s\",\"params\":%s}",
	                                            ++agent->id, method, params);

	agent_send(agent, request);
	while (TRUE)
	{
		g_autofree gchar *line = g_data_input_stream_read_line(agent->out, NULL, NULL, NULL);
		g_autoptr(JsonNode) node = NULL;
		JsonObject *object;

		g_assert_nonnull(line);
		node = json_from_string(line, NULL);
		g_assert_nonnull(node);
		object = json_node_get_object(node);
		if (json_object_has_member(object, "id") && json_object_get_int_member(object, "id") == agent->id)
			return json_object_ref(object);
	}
}

/* Calls a tool and gives its text; @failed says whether it is an error. */
static gchar *
agent_call(
	Agent       *agent,
	const gchar *tool,
	const gchar *arguments,
	gboolean    *failed
){
	g_autofree gchar *params = g_strdup_printf("{\"name\":\"%s\",\"arguments\":%s}", tool, arguments);
	g_autoptr(JsonObject) answer = agent_ask(agent, "tools/call", params);
	JsonObject *result;

	if (json_object_has_member(answer, "error"))
	{
		*failed = TRUE;
		return g_strdup(json_object_get_string_member(json_object_get_object_member(answer, "error"), "message"));
	}
	result = json_object_get_object_member(answer, "result");
	*failed = json_object_get_boolean_member_with_default(result, "isError", FALSE);
	return g_strdup(json_object_get_string_member(json_array_get_object_element(json_object_get_array_member(result, "content"), 0), "text"));
}

static void
agent_open(
	Agent *agent
){
	g_autoptr(GError) error = NULL;
	g_autoptr(JsonObject) answer = NULL;

	agent->id = 0;
	agent->process = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error, "timeout", "60", BUSBAR_TEST_BINARY, "mcp", NULL);
	g_assert_no_error(error);
	agent->in = g_subprocess_get_stdin_pipe(agent->process);
	agent->out = g_data_input_stream_new(g_subprocess_get_stdout_pipe(agent->process));
	answer = agent_ask(agent, "initialize",
	                   "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}");
	g_assert_cmpstr(json_object_get_string_member(json_object_get_object_member(json_object_get_object_member(answer, "result"), "serverInfo"), "name"),
	                ==, "busbar");
	agent_send(agent, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}");
}

/* It ends by itself, and well, once the agent is gone. */
static void
agent_close(
	Agent *agent
){
	g_assert_true(g_output_stream_close(agent->in, NULL, NULL));
	g_assert_true(g_subprocess_wait(agent->process, NULL, NULL));
	g_assert_true(g_subprocess_get_if_exited(agent->process));
	g_assert_cmpint(g_subprocess_get_exit_status(agent->process), ==, 0);
	g_object_unref(agent->out);
	g_object_unref(agent->process);
}

static void
set_enabled(
	const gchar *value
){
	g_autofree gchar *command = g_strdup_printf("%s config set mcp.enabled %s", BUSBAR_TEST_BINARY, value);
	gint status = -1;

	g_assert_true(g_spawn_command_line_sync(command, NULL, NULL, &status, NULL));
	g_assert_cmpint(status, ==, 0);
}

/* It is off until the user turns it on. */
static void
test_off(void)
{
	g_autofree gchar *err = NULL;
	gint status = 0;

	set_enabled("false");
	g_assert_true(g_spawn_command_line_sync(BUSBAR_TEST_BINARY " mcp", NULL, &err, &status, NULL));
	g_assert_cmpint(WEXITSTATUS(status), ==, 1);
	g_assert_nonnull(strstr(err, "mcp.enabled"));
}

/* A tool for each page, all of them read-only, and no other. */
static void
test_tools(void)
{
	Agent agent;
	g_autoptr(JsonObject) answer = NULL;
	JsonArray *tools;
	guint i;

	set_enabled("true");
	agent_open(&agent);
	answer = agent_ask(&agent, "tools/list", "{}");
	tools = json_object_get_array_member(json_object_get_object_member(answer, "result"), "tools");
	g_assert_cmpuint(json_array_get_length(tools), ==, BUSBAR_N_PAGES);
	for (i = 0; i < json_array_get_length(tools); i++)
	{
		JsonObject *tool = json_array_get_object_element(tools, i);
		JsonObject *hints = json_object_get_object_member(tool, "annotations");
		const gchar *name = json_object_get_string_member(tool, "name");
		g_autofree gchar *text = NULL;
		BusbarPage page;
		gboolean failed;

		g_assert_true(busbar_page_from_name(name, &page));
		g_assert_true(json_object_get_boolean_member(hints, "readOnlyHint"));
		g_assert_false(json_object_get_boolean_member_with_default(hints, "destructiveHint", TRUE));
		text = agent_call(&agent, name, "{\"device\":\"Fast\",\"ids\":true}", &failed);
		g_test_message("%s: %s", name, text);
		g_assert_false(failed);
		g_assert_cmpstr(text, !=, "");
		/* not even when it asks for them */
		g_assert_null(strstr(text, "SECRET"));
	}
	agent_close(&agent);
}

typedef struct
{
	const gchar *tool;
	const gchar *arguments;
	gboolean     failed;
	const gchar *has;
} Case;

static const Case cases[] =
{
	{ "devices", "{\"filter\":\"bus:usb\"}", FALSE, "Fast" },
	{ "devices", "{\"filter\":\"nosuchthing\"}", FALSE, NULL },
	{ "devices", "{\"format\":\"json\"}", FALSE, "\"devices\"" },
	{ "devices", "{\"format\":\"pdf\"}", TRUE, "no such format" },
	{ "devices", "{\"sort\":\"nosuch\"}", TRUE, "no column" },
	{ "devices", "{\"filter\":7,\"all\":\"yes\",\"sort\":null,\"format\":[]}", FALSE, "Fast" },
	{ "device", "{}", TRUE, "Which device" },
	{ "device", "{\"device\":\"nosuch\"}", TRUE, "nosuch" },
	{ "eject", "{\"device\":\"Fast\"}", TRUE, NULL },
	{ "scan", "{}", TRUE, NULL }
};

static void
test_calls(void)
{
	Agent agent;
	guint i;

	set_enabled("true");
	agent_open(&agent);
	for (i = 0; i < G_N_ELEMENTS(cases); i++)
	{
		gboolean failed;
		g_autofree gchar *text = agent_call(&agent, cases[i].tool, cases[i].arguments, &failed);

		g_test_message("%s %s: %s", cases[i].tool, cases[i].arguments, text);
		g_assert_cmpint(failed, ==, cases[i].failed);
		if (cases[i].has != NULL)
			g_assert_nonnull(strstr(text, cases[i].has));
	}
	agent_close(&agent);
}

int
main(
	int    argc,
	char **argv
){
	gint result;

	g_test_init(&argc, &argv, NULL);
	root = fixture_build("desktop.tree");
	g_setenv("BUSBAR_ROOT", root, TRUE);
	g_test_add_func("/mcp/off", test_off);
	g_test_add_func("/mcp/tools", test_tools);
	g_test_add_func("/mcp/calls", test_calls);
	result = g_test_run();
	fixture_remove(root);
	g_free(root);
	return result;
}
