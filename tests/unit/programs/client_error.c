/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The reasons that the client library tells. Who serves its requests is a fake, which has the next answer. */

#include <stdbool.h>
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
#define ASSERT_ALL_FAIL(expected_code, expected_text, busy, exists)                                                    \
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
			     ocre_context_pull_image(context, "u", "a", 2, &error) == (exists ? 1 : -1));              \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_start(container, &error) == -1);             \
		ASSERT_FAILS(expected_code, expected_text,                                                             \
			     ocre_container_start_and_wait(container, NULL, -1, &error) == -1);                        \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_pause(container, &error) == -1);             \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_unpause(container, &error) == -1);           \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_stop(container, &error) == -1);              \
		ASSERT_FAILS(expected_code, expected_text, ocre_container_kill(container, &error) == -1);              \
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
	ASSERT_ALL_FAIL(FAILED, "There is no daemon", false, false);

	/* All the codes */

	next_answer = "ocre 1 error not_found\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(NOT_FOUND, "The reason", false, false);
	next_answer = "ocre 1 error exists\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(EXISTS, "The reason", false, true);
	next_answer = "ocre 1 error in_use\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(IN_USE, "The reason", true, false);
	next_answer = "ocre 1 error not_running\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(NOT_RUNNING, "The reason", false, false);
	next_answer = "ocre 1 error failed\nmessage=The reason\n\n";
	ASSERT_ALL_FAIL(FAILED, "The reason", false, false);

	/* The library does not have this one */

	next_answer = "ocre 1 error busy\nmessage=Too many\n\n";
	ASSERT_ALL_FAIL(FAILED, "Too many", false, false);
}

static void test_text_of_another_daemon(void)
{
	/* The protocol allows several messages, and none. They go to the terminal, so they are not trusted. */

	next_answer = "ocre 1 error failed\nmessage=one\nother=x\nmessage=two\n\n";
	ASSERT_FAILS(FAILED, "one; two", ocre_container_kill(container, &error));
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
	ASSERT_SUCCEEDS(!ocre_context_pull_image(context, "u", "a", 2, &error));
	ASSERT_SUCCEEDS(!ocre_container_start(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_start_and_wait(container, NULL, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_pause(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_unpause(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_stop(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_kill(container, &error));
	ASSERT_SUCCEEDS(!ocre_container_wait(container, NULL, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_logs(container, false, -1, 1, 2, &error));
	ASSERT_SUCCEEDS(!ocre_container_attach(container, 0, 1, 2, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_remove_container(context, container, &error));
	container = NULL;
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
	ASSERT_FAILS(FAILED, "There is no context, no URL or no name",
		     ocre_context_pull_image(context, "u", NULL, 2, &error));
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
	RUN_TEST(test_wrong_arguments);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
