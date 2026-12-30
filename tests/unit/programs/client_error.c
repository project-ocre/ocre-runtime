/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The reasons that the client library tells. Who serves its requests is a fake, which has the next answer. */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <ocre/ocre.h>

#include "../../../src/programs/daemon/client/connection.h"

#include "error_check.h"
#include "fail_alloc.h"

struct connection {
	int unused;
};

static struct connection connection;
static bool open_fails;

/* As it is sent. NULL if there is no answer. */
static const char *next_answer;
static bool cancelled;

struct connection *ocre_connection_open(const char *workdir, struct ocre_error *e)
{
	if (open_fails) {
		ocre_error_set(e, OCRE_ERROR_IN_USE, "Somebody else uses '%s'", workdir);
		return NULL;
	}

	return &connection;
}

bool ocre_connection_is_local(const struct connection *connection)
{
	return true;
}

bool ocre_connection_is_private(const struct connection *connection)
{
	return true;
}

void ocre_connection_close(struct connection *c)
{
	TEST_ASSERT_EQUAL_PTR(&connection, c);
}

int ocre_connection_call(struct connection *c, const struct ocre_ipc_message *request, const int *fds,
			 struct ocre_ipc_wait *wait, struct ocre_ipc_message *answer, struct ocre_error *e)
{
	TEST_ASSERT_EQUAL_PTR(&connection, c);

	if (cancelled && wait) {
		wait->cancelled = true;
		return -1;
	}

	if (!next_answer) {
		ocre_error_set(e, OCRE_ERROR_FAILED, "There is no daemon");
		return -1;
	}

	/* A bad answer is a mistake of the test */

	const enum ocre_ipc_error rc = ocre_ipc_decode(next_answer, strlen(next_answer), true, answer);
	if (rc == OCRE_IPC_ERROR_FAILED) {
		ocre_ipc_clear(answer);
		ocre_error_set(e, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	TEST_ASSERT_EQUAL_INT(OCRE_IPC_OK, rc);

	return 0;
}

static struct ocre_context *context;
static struct ocre_container *container;

static struct ocre_container *create(struct ocre_error *e)
{
	return ocre_context_create_container(context, "image.wasm", "c", true, NULL, e);
}

void setUp(void)
{
	open_fails = false;
	cancelled = false;
	next_answer = "ocre 1 ok\nid=c\n\n";
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);
	container = create(NULL);
	TEST_ASSERT_NOT_NULL(container);
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_error_clear(&error);
	ocre_destroy_context(context);
}

static void ignore_container(void *arg, const struct ocre_container_info *info)
{
}

static void ignore_image(void *arg, const struct ocre_image *image)
{
}

static void ignore_field(void *arg, const char *field, const char *value)
{
}

static const char *const image_names[] = {"a", "b:1", NULL};

static void ignore_volume(void *arg, const char *name)
{
}

static void test_context(void)
{
	struct ocre_context *other;

	ASSERT_SUCCEEDS((other = ocre_create_context("dir", &error)));
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));

	open_fails = true;
	ASSERT_FAILS(IN_USE, "Somebody else uses 'dir'", !ocre_create_context("dir", &error));

	fail_alloc_start(1);
	ASSERT_FAILS(FAILED, "Not enough memory", !ocre_create_context("dir", &error));
}

/* What each function returns if the daemon answers this */
#define ASSERT_ALL_FAIL(expected_code, expected_text, busy)                                                            \
	do {                                                                                                           \
		ASSERT_FAILS(expected_code, expected_text, !create(&error));                                           \
		ASSERT_FAILS(expected_code, expected_text, !ocre_context_get_container_by_id(context, "c", &error));   \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_get_containers(context, NULL, ignore_container, NULL, &error) == -1);        \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_get_images(context, NULL, ignore_image, NULL, &error) == -1);                \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_get_volumes(context, ignore_volume, NULL, &error) == -1);                    \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_remove_container(context, container, &error) == -1);                         \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_remove_image(context, "a", &error) == (busy ? 1 : -1));                      \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_remove_volume(context, "a", &error) == (busy ? 1 : -1));                     \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_prune_images(context, true, true, ignore_image, NULL, &error) ==             \
				     (busy ? 1 : -1));                                                                 \
		ASSERT_FAILS(expected_code, expected_text, ocre_context_tag_image(context, "a", "b", &error) == -1);   \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_inspect_image(context, "a", ignore_field, NULL, &error) == -1);              \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_save_image(context, image_names, 1, &error) == -1);                          \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_load_image(context, 0, NULL, NULL, &error) == -1);                           \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_context_download_image(context, "u", "a", 2, NULL, &error) == -1);                   \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_start(container, &error) == -1);             \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_container_start_and_wait(container, NULL, -1, &error) == -1);                        \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_pause(container, &error) == -1);             \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_unpause(container, &error) == -1);           \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_stop(container, &error) == -1);              \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_kill(container, &error) == -1);              \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_container_stop_and_wait(container, 1, -1, &error) == -1);                            \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_kill_and_wait(container, -1, &error) == -1); \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_wait(container, NULL, -1, &error) == -1);    \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_container_logs(container, false, -1, 1, 2, &error) == -1);                           \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_container_attach(container, 0, 1, 2, NULL, &error) == -1);                           \
	} while (0)

static void test_failures(void)
{
	/* Nobody answers */

	next_answer = NULL;
	ASSERT_ALL_FAIL(FAILED, "There is no daemon", false);

	/* All the codes */

	next_answer = "ocre 1 error not_found\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(NOT_FOUND, "The reason", false);
	next_answer = "ocre 1 error exists\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(EXISTS, "The reason", false);
	next_answer = "ocre 1 error in_use\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(IN_USE, "The reason", true);
	next_answer = "ocre 1 error not_running\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(NOT_RUNNING, "The reason", false);
	next_answer = "ocre 1 error failed\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(FAILED, "The reason", false);

	/* The library does not have this one */

	next_answer = "ocre 1 error busy\nmessage=Too many\n\n";
	ASSERT_ALL_FAIL(FAILED, "Too many", false);
}

static void test_text_of_another_daemon(void)
{
	/* The protocol allows several messages, and none. They go to the terminal, so they are not trusted. */

	next_answer = "ocre 1 error failed\nmessage=one\nother=x\nmessage=two\n\n";
	ASSERT_FAILS(FAILED, "one\ntwo", ocre_container_kill(container, &error));
	next_answer = "ocre 1 error not_running\n\n";
	ASSERT_FAILS(NOT_RUNNING, "The reason is not known", ocre_container_kill(container, &error));
	next_answer = "ocre 1 error failed\nmessage=a\x1b[31m\\nb\n\n";
	ASSERT_FAILS(FAILED, "a?[31m?b", ocre_container_kill(container, &error));
}

static void test_success(void)
{
	next_answer = "ocre 1 ok\nid=c\nimage=image.wasm\nstatus=running\n\n";
	ASSERT_SUCCEEDS(create(&error) == container);
	ASSERT_SUCCEEDS(ocre_context_get_container_by_id(context, "c", &error) == container);
	ASSERT_SUCCEEDS(!ocre_context_get_containers(context, NULL, ignore_container, NULL, &error));

	next_answer = "ocre 1 ok\n\n";
	ASSERT_SUCCEEDS(!ocre_context_get_images(context, NULL, ignore_image, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_get_volumes(context, ignore_volume, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_remove_image(context, "a", &error));
	ASSERT_SUCCEEDS(!ocre_context_remove_volume(context, "a", &error));
	ASSERT_SUCCEEDS(!ocre_context_prune_images(context, false, false, ignore_image, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_tag_image(context, "a", "b", &error));
	ASSERT_SUCCEEDS(!ocre_context_inspect_image(context, "a", ignore_field, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_save_image(context, image_names, 1, &error));
	ASSERT_SUCCEEDS(!ocre_context_load_image(context, 0, NULL, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_download_image(context, "u", "a", 2, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_container_start(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_start_and_wait(container, NULL, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_pause(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_unpause(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_stop(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_kill(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_stop_and_wait(container, 1, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_kill_and_wait(container, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_wait(container, NULL, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_logs(container, false, -1, 1, 2, &error));
	ASSERT_SUCCEEDS(!ocre_container_attach(container, 0, 1, 2, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_remove_container(context, container, &error));
	container = NULL;
}

static char answered[1024];

static void add_answer(const char *format, const char *first, const char *second)
{
	const size_t len = strlen(answered);

	snprintf(answered + len, sizeof(answered) - len, format, first ? first : "-", second ? second : "-");
}

static void add_image(void *arg, const struct ocre_image *image)
{
	add_answer("%s %s ", image->name, image->digest);
	add_answer("%s %s", image->platform, image->created);
	snprintf(answered + strlen(answered), sizeof(answered) - strlen(answered), " %ju\n", (uintmax_t)image->size);
}

static void add_field(void *arg, const char *field, const char *value)
{
	add_answer("%s: %s\n", field, value);
}

static void add_text(void *arg, const char *text)
{
	add_answer("%s\n%s", text, "");
}

static void add_loaded(void *arg, const char *name, const char *digest)
{
	(void)arg;
	add_answer("%s %s\n", name ? name : "-", digest);
}

/* What the daemon answers arrives, and what a newer one adds does no harm */
static void test_answers(void)
{
	const struct ocre_image_options options = {.loaded = add_loaded, .warning = add_text};
	const struct ocre_container_args arguments = {.warning = add_text};

	answered[0] = '\0';
	next_answer = "ocre 1 ok\nname=a:1\ndigest=sha256:1\nplatform=wasip1/wasm\nsize=3\ncreated=2026\nnew=x\n"
		      "name=\ndigest=sha256:2\nsize=0\nname=old.wasm\nsize=5\n\n";
	ASSERT_SUCCEEDS(!ocre_context_get_images(context, NULL, add_image, NULL, &error));
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1 wasip1/wasm 2026 3\n- sha256:2 - - 0\nold.wasm - - - 5\n", answered);
	answered[0] = '\0';
	ASSERT_SUCCEEDS(!ocre_context_prune_images(context, true, false, add_image, NULL, &error));
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1 wasip1/wasm 2026 3\n- sha256:2 - - 0\nold.wasm - - - 5\n", answered);

	answered[0] = '\0';
	next_answer = "ocre 1 ok\nname=a:1\ndigest=sha256:1\nname=b:2\ndigest=sha256:2\nwarning=x\n"
		      "name=a\x1b[31m\ndigest=sha256:3\nname=c:3\ndigest=\x1b[31m\ndigest=sha256:4\n\n";
	ASSERT_SUCCEEDS(!ocre_context_load_image(context, 0, NULL, &options, &error));
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1\nb:2 sha256:2\nx\n- sha256:4\n", answered);

	answered[0] = '\0';
	ASSERT_SUCCEEDS(!ocre_context_pull_image(context, "a", 2, &options, &error));
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1\nb:2 sha256:2\nx\n- sha256:4\n", answered);
	ASSERT_SUCCEEDS(!ocre_context_pull_image(context, "a", 2, NULL, &error));

	/* One is damaged, and the user still sees the others */

	answered[0] = '\0';
	next_answer = "ocre 1 error failed\nname=a:1\ndigest=sha256:1\nsize=3\nmessage=It is damaged\n\n";
	ASSERT_FAILS(FAILED, "It is damaged", ocre_context_get_images(context, NULL, add_image, NULL, &error) == -1);
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1 - - 3\n", answered);

	/* The first one was stored before the failure */

	answered[0] = '\0';
	next_answer = "ocre 1 error failed\nname=a:1\ndigest=sha256:1\nname=b:2\nmessage=It is damaged\n\n";
	ASSERT_FAILS(FAILED, "It is damaged", ocre_context_load_image(context, 0, NULL, &options, &error) == -1);
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1\n", answered);

	/* The same for what was removed */

	answered[0] = '\0';
	next_answer = "ocre 1 error failed\nname=a:1\ndigest=sha256:1\nsize=3\nmessage=It is damaged\n\n";
	ASSERT_FAILS(FAILED, "It is damaged",
		     ocre_context_prune_images(context, true, false, add_image, NULL, &error) == -1);
	TEST_ASSERT_EQUAL_STRING("a:1 sha256:1 - - 3\n", answered);

	answered[0] = '\0';
	next_answer = "ocre 1 ok\nname=a:1\nenv=A=1\\n2\na_name_that_is_longer_than_all_that_we_know=x\n\n";
	ASSERT_SUCCEEDS(!ocre_context_inspect_image(context, "a", add_field, NULL, &error));
	TEST_ASSERT_EQUAL_STRING("name: a:1\nenv: A=1\n2\na_name_that_is_longer_than_all_: x\n", answered);

	answered[0] = '\0';
	next_answer = "ocre 1 ok\nwarning=one\nid=c\nwarning=t\x1b[31mwo\n\n";
	ASSERT_SUCCEEDS(ocre_context_create_container(context, "a", "c", true, &arguments, &error) == container);
	TEST_ASSERT_EQUAL_STRING("one\nt?[31mwo\n", answered);
}

static void test_cancelled(void)
{
	cancelled = true;
	ASSERT_SUCCEEDS(ocre_container_start_and_wait(container, NULL, 0, &error) == 1);
	ASSERT_SUCCEEDS(ocre_container_wait(container, NULL, 0, &error) == 1);
	ASSERT_SUCCEEDS(ocre_container_logs(container, true, 0, 1, 2, &error) == 1);
}

static void test_invalid_answers(void)
{
	next_answer = "ocre 1 ok\n\n";
	ASSERT_FAILS(FAILED, "Invalid answer: missing container ID", !create(&error));
	ASSERT_FAILS(FAILED, "Invalid answer: missing container",
		     !ocre_context_get_container_by_id(context, "c", &error));

	next_answer = "ocre 1 ok\nid=A\nname=A\nimage=a\nstatus=running\n\n";
	ASSERT_FAILS(FAILED, "Invalid answer: invalid container",
		     !ocre_context_get_container_by_id(context, "c", &error));
	ASSERT_FAILS(FAILED, "Invalid answer: invalid container",
		     ocre_context_get_containers(context, NULL, ignore_container, NULL, &error));
	ASSERT_FAILS(FAILED, "Invalid answer: invalid image",
		     ocre_context_get_images(context, NULL, ignore_image, NULL, &error));
	ASSERT_FAILS(FAILED, "Invalid answer: invalid volume",
		     ocre_context_get_volumes(context, ignore_volume, NULL, &error));
}

static void test_invalid_images(void)
{
	static const char *const invalid[] = {
		"name=a\x1b\ndigest=x\nsize=1",
		"name=\nsize=1",
		"name=a\ndigest=x",
		"name=a\ndigest=x\nsize=1x",
		"name=a\ndigest=x\nsize=-1",
		"name=a\ndigest=x\nsize=",
		"name=a\ndigest=a b\nsize=1",
		"name=a\nplatform=\x7f\nsize=1",
		"name=a\ncreated=a b\nsize=1",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		char answer[128];

		snprintf(answer, sizeof(answer), "ocre 1 ok\n%s\n\n", invalid[i]);
		next_answer = answer;
		ASSERT_FAILS(FAILED, "Invalid answer: invalid image",
			     ocre_context_get_images(context, NULL, ignore_image, NULL, &error));
	}
}

static void test_wrong_arguments(void)
{
	static const char none[] = "There is no container";

	ASSERT_FAILS(FAILED, "There is no context",
		     !ocre_context_create_container(NULL, "a", NULL, true, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no container ID",
		     !ocre_context_get_container_by_id(context, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no container",
		     ocre_context_remove_container(context, NULL, &error));
	ASSERT_FAILS(NOT_FOUND, "The container does not exist",
		     ocre_context_remove_container(context, (struct ocre_container *)&connection, &error));
	ASSERT_FAILS(FAILED, "There is no context or no name", ocre_context_remove_image(context, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no URL",
		     ocre_context_download_image(context, NULL, "a", 2, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no file",
		     ocre_context_load_image(context, -1, NULL, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no name or file",
		     ocre_context_save_image(context, &image_names[2], 1, &error));
	ASSERT_FAILS(FAILED, "There is no context or no name", ocre_context_tag_image(context, "a", NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no name or function",
		     ocre_context_inspect_image(context, "a", NULL, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_prune_images(context, true, true, NULL, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_get_images(context, NULL, NULL, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_get_volumes(context, NULL, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_get_containers(context, NULL, NULL, NULL, &error));
	ASSERT_FAILS(FAILED, none, ocre_container_start(NULL, &error));
	ASSERT_FAILS(FAILED, none, ocre_container_start_and_wait(NULL, NULL, -1, &error));
	ASSERT_FAILS(FAILED, none, ocre_container_pause(NULL, &error));
	ASSERT_FAILS(FAILED, none, ocre_container_wait(NULL, NULL, -1, &error));
	ASSERT_FAILS(FAILED, none, ocre_container_logs(NULL, false, -1, 1, 2, &error));
	ASSERT_FAILS(FAILED, none, ocre_container_attach(NULL, 0, 1, 2, NULL, &error));
}

/* Whatever cannot be allocated, there is a reason */
static void test_without_memory(void)
{
	bool failed = true;

	next_answer = "ocre 1 error not_running\nmessage=The reason\n\n";

	for (int i = 1; failed; i++) {
		memset(&error, 0xa5, sizeof(error));
		fail_alloc_start(i);
		TEST_ASSERT_EQUAL_INT(-1, ocre_container_kill(container, &error));
		failed = fail_alloc_stop();

		/* The code can still be there */

		TEST_ASSERT_TRUE(error.code == OCRE_ERROR_FAILED || error.code == OCRE_ERROR_NOT_RUNNING);
		TEST_ASSERT_NOT_NULL(error.text);
		ocre_error_clear(&error);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_context);
	RUN_TEST(test_failures);
	RUN_TEST(test_text_of_another_daemon);
	RUN_TEST(test_success);
	RUN_TEST(test_cancelled);
	RUN_TEST(test_invalid_answers);
	RUN_TEST(test_answers);
	RUN_TEST(test_invalid_images);
	RUN_TEST(test_wrong_arguments);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
