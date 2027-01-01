/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The reasons that the public functions tell. Check ocre/error.h. */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "error_check.h"
#include "ocre_fixture.h"

int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg);

static bool pthread_create_fails;

int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg)
{
	return pthread_create_fails ? EAGAIN : __real_pthread_create(thread, attr, func, arg);
}

void setUp(void)
{
	pthread_create_fails = false;
	ocre_fixture_set_up();
}

void tearDown(void)
{
	ocre_error_clear(&error);
	ocre_fixture_tear_down();
}

/* The structure */

static void test_set_and_clear(void)
{
	struct ocre_error e = {0};

	ocre_error_set(&e, OCRE_ERROR_EXISTS, "%s %d", "text", 7);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_EXISTS, e.code);
	TEST_ASSERT_EQUAL_STRING("text 7", e.text);

	for (int i = 0; i < 2; i++) {
		ocre_error_clear(&e);
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, e.code);
		TEST_ASSERT_NULL(e.text);
	}

	/* It can be used again */

	ocre_error_set(&e, OCRE_ERROR_FAILED, "again");
	TEST_ASSERT_EQUAL_STRING("again", e.text);
	ocre_error_clear(&e);
}

/* For a list */
static void test_add_line(void)
{
	struct ocre_error e = {0};

	ocre_error_add_line(&e, "without a reason");
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, e.code);
	TEST_ASSERT_NULL(e.text);

	ocre_error_set(&e, OCRE_ERROR_EXISTS, "first\nline");
	ocre_error_add_line(&e, "%s %d", "second", 2);
	ocre_error_add_line(&e, "third\r\nline");
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_EXISTS, e.code);
	TEST_ASSERT_EQUAL_STRING("first?line\nsecond 2\nthird??line", e.text);
	ocre_error_clear(&e);
	ocre_error_add_line(NULL, "nobody");
}

static void test_null(void)
{
	ocre_error_set(NULL, OCRE_ERROR_FAILED, "Nobody wants %s", "it");
	ocre_error_clear(NULL);
}

/* The function that finds the problem knows the most about it */
static void test_first_reason(void)
{
	struct ocre_error e = {0};

	ocre_error_set(&e, OCRE_ERROR_NOT_FOUND, "first");
	ocre_error_set(&e, OCRE_ERROR_FAILED, "second");
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, e.code);
	TEST_ASSERT_EQUAL_STRING("first", e.text);
	ocre_error_clear(&e);
}

/* There is always an error after a failure, whatever a runtime engine or a driver gives us */
static void test_invalid_code(void)
{
	const int codes[] = {OCRE_ERROR_NONE, -1, INT_MIN, OCRE_ERROR_FAILED + 1, INT_MAX};
	struct ocre_error e = {0};

	for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
		ocre_error_set(&e, codes[i], "first");
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, e.code);
		TEST_ASSERT_EQUAL_STRING("first", e.text);

		/* It counts as the first reason, so nothing is lost */

		ocre_error_set(&e, OCRE_ERROR_NOT_FOUND, "second");
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, e.code);
		TEST_ASSERT_EQUAL_STRING("first", e.text);
		ocre_error_clear(&e);
	}
}

static void test_long_text(void)
{
#ifdef OCRE_TEST_BOARD_DIRECTORY
	const size_t len = 20000;
#else
	const size_t len = 1000000;
#endif
	struct ocre_error e = {0};
	char *text = malloc(len + 1);

	TEST_ASSERT_NOT_NULL(text);
	memset(text, 'a', len);
	text[len] = '\0';

	ocre_error_set(&e, OCRE_ERROR_FAILED, "%s", text);
	TEST_ASSERT_EQUAL_size_t(len, strlen(e.text));
	ocre_error_clear(&e);
	free(text);
}

/* It is one line, and a name cannot change the terminal of the user */
static void test_control_characters(void)
{
	struct ocre_error e = {0};

	ocre_error_set(&e, OCRE_ERROR_FAILED, "a\nb\x1b[31m\x7f\t\xc3\xa9");
	TEST_ASSERT_EQUAL_STRING("a?b?[31m??\xc3\xa9", e.text);
	ocre_error_clear(&e);

	/* U+0080, U+009B, U+009F, U+00A0, and a character that has the same byte at the end as the second one */

	ocre_error_set(&e, OCRE_ERROR_FAILED, "\xc2\x80|\xc2\x9b|\xc2\x9f|\xc2\xa0|\xc3\x9b|\xc2");
	TEST_ASSERT_EQUAL_STRING("??|??|??|\xc2\xa0|\xc3\x9b|\xc2", e.text);
	ocre_error_clear(&e);
}

static void test_without_memory(void)
{
	struct ocre_error e = {0};

	for (int i = 0; i < 2; i++) {
		fail_alloc_start(1);
		ocre_error_set(&e, OCRE_ERROR_NOT_FOUND, "text");
		TEST_ASSERT_TRUE(fail_alloc_stop());
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, e.code);
		TEST_ASSERT_EQUAL_STRING("Not enough memory", e.text);

		/* Another one does not free it */

		ocre_error_set(&e, OCRE_ERROR_FAILED, "other");
		TEST_ASSERT_EQUAL_STRING("Not enough memory", e.text);

		ocre_error_clear(&e);
		ocre_error_clear(&e);
		TEST_ASSERT_NULL(e.text);
	}

	fail_alloc_start(1);
	ocre_error_set(NULL, OCRE_ERROR_FAILED, "text");
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

/* The functions. Each one with a success and with a failure. */

static void test_context(void)
{
	char expected[256];
	struct ocre_context *other;

	ASSERT_SUCCEEDS((other = ocre_create_context(tmp_path("other"), &error)));
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));

	snprintf(expected, sizeof(expected), "Working directory '%s' is in use by another context of this program",
		 tmp_dir);
	ASSERT_FAILS(IN_USE, expected, !ocre_create_context(tmp_dir, &error));

	tmp_write("file", "x", 1);
	snprintf(expected, sizeof(expected), "Path '%s' is not a directory", tmp_path("file"));
	ASSERT_FAILS(FAILED, expected, !ocre_create_context(tmp_path("file"), &error));
}

static struct ocre_container *create(const char *image, const char *id, const struct ocre_container_args *args)
{
	return ocre_context_create_container(context, image, id, true, args, &error);
}

static void test_create(void)
{
	char missing[100], first[80], second[80];

	snprintf(missing, sizeof(missing), "Cannot use '/does/not/exist': %s", strerror(ENOENT));
	snprintf(first, sizeof(first), "%s:/a", tmp_dir);
	snprintf(second, sizeof(second), "%s:/b/../a", tmp_dir);

	const struct {
		struct ocre_container_args args;
		const char *text;
	} cases[] = {
		{{.runtime = "nothing"}, "There is no runtime engine 'nothing'"},
		{{.restart = "nothing"},
		 "Invalid restart policy 'nothing'. Valid are no, on-failure[:MAX_RETRIES], always and unless-stopped"},
		{{.restart = "always", .auto_remove = true},
		 "Only a detached container that is not automatically removed can have a restart policy"},
		{{.mounts = (const char *[]){"/a", NULL}},
		 "Invalid mount format: '/a': must be <source>:<destination>[:ro]"},
		{{.mounts = (const char *[]){"/does/not/exist:/a", NULL}}, missing},
		{{.mounts = (const char *[]){first, second, NULL}}, "Something else is mounted on '/a'"},
		{{.devices = (const char *[]){"a=null", NULL}},
		 "Invalid device format: 'a=null': path must be absolute"},
		{{.devices = (const char *[]){"/a/../..=null", NULL}},
		 "The path of '/a/../..=null' is outside of the root directory"},
	};

	ASSERT_SUCCEEDS(create("image.wasm", "c", NULL));
	ASSERT_FAILS(EXISTS, "Container with ID 'c' already exists", !create("image.wasm", "c", NULL));

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		ASSERT_FAILS(FAILED, cases[i].text, !create("image.wasm", NULL, &cases[i].args));
	}

	ASSERT_FAILS(
		FAILED,
		"Invalid characters in container ID 'A'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and cannot "
		"start with '.' or '-'",
		!create("image.wasm", "A", NULL));
	ASSERT_FAILS(NOT_FOUND,
		     "There is no local image 'other:1.0'. To download one, give the full name, such as "
		     "ghcr.io/user/other:1.0",
		     !create("other:1.0", NULL, NULL));
	ASSERT_FAILS(FAILED, "There is no name of an image", !create(NULL, NULL, NULL));
	ASSERT_FAILS(FAILED, "There is no context",
		     !ocre_context_create_container(NULL, "image.wasm", NULL, true, NULL, &error));
}

/* Another one is only used if the runtime engine tells nothing */
static void test_create_with_the_reason_of_the_runtime(void)
{
	fake.create_fails = true;
	ASSERT_FAILS(FAILED, "The runtime engine 'wamr/wasip1' failed to create the container",
		     !create("image.wasm", NULL, NULL));

	fake.create_error = "This is the problem";
	ASSERT_FAILS(NOT_FOUND, "This is the problem", !create("image.wasm", NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

/* Whatever cannot be allocated, there is a reason, and nothing leaks */
static void test_create_without_memory(void)
{
	char mount[80];
	bool failed = true;
	const struct ocre_container_args args = {
		.mounts = (const char *[]){mount, "data:/b", NULL},
		.devices = (const char *[]){"/c=null", NULL},
		.capabilities = (const char *[]){"filesystem", NULL},
	};

	snprintf(mount, sizeof(mount), "%s:/a", tmp_dir);

	for (int i = 1; failed; i++) {
		memset(&error, 0xa5, sizeof(error));
		fail_alloc_start(i);
		const struct ocre_container *container = create("image.wasm", "c", &args);
		failed = fail_alloc_stop();

		TEST_ASSERT_EQUAL(!container, error.code != OCRE_ERROR_NONE);
		TEST_ASSERT_EQUAL(!container, error.text != NULL);

		if (container) {
			break;
		}

		ocre_error_clear(&error);
	}
}

static void test_get(void)
{
	struct ocre_container *container = create_container("c");

	ASSERT_SUCCEEDS(ocre_context_get_container_by_id(context, "c", &error) == container);
	ASSERT_FAILS(NOT_FOUND, "Container 'x' does not exist",
		     !ocre_context_get_container_by_id(context, "x", &error));
	ASSERT_FAILS(FAILED, "There is no context or no container ID",
		     !ocre_context_get_container_by_id(NULL, "c", &error));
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

static void test_lists(void)
{
	create_container("c");
	store_image(tmp_dir, "a", NULL);

	ASSERT_SUCCEEDS(!ocre_context_get_containers(context, NULL, ignore_container, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_get_containers(context, "c", ignore_container, NULL, &error));
	ASSERT_FAILS(NOT_FOUND, "Container 'x' does not exist",
		     ocre_context_get_containers(context, "x", ignore_container, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_get_containers(context, NULL, NULL, NULL, &error));

	ASSERT_SUCCEEDS(!ocre_context_get_images(context, NULL, ignore_image, NULL, &error));
	ASSERT_SUCCEEDS(!ocre_context_get_images(context, "a", ignore_image, NULL, &error));
	ASSERT_FAILS(NOT_FOUND, "Image 'x:latest' does not exist",
		     ocre_context_get_images(context, "x", ignore_image, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_get_images(NULL, NULL, ignore_image, NULL, &error));

	ASSERT_SUCCEEDS(!ocre_context_get_volumes(context, ignore_volume, NULL, &error));
	ASSERT_FAILS(FAILED, "There is no context or no function",
		     ocre_context_get_volumes(NULL, ignore_volume, NULL, &error));
}

static void test_remove(void)
{
	const struct ocre_container_args args = {.mounts = (const char *[]){"data:/data", NULL}};
	struct ocre_container *container;

	ASSERT_SUCCEEDS((container = create("image.wasm", "c", &args)));

	ASSERT_FAILS(IN_USE, "Volume 'data' is used by container 'c'",
		     ocre_context_remove_volume(context, "data", &error) == 1);
	ASSERT_FAILS(IN_USE, "Image 'image.wasm' is used by container 'c'",
		     ocre_context_remove_image(context, "image.wasm", &error) == 1);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_FAILS(IN_USE, "Container 'c' is running",
		     ocre_context_remove_container(context, container, &error) == -1);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	ASSERT_FAILS(IN_USE, "Container 'c' is paused",
		     ocre_context_remove_container(context, container, &error) == -1);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	ASSERT_SUCCEEDS(!ocre_context_remove_container(context, container, &error));
	ASSERT_FAILS(NOT_FOUND, "The container does not exist",
		     ocre_context_remove_container(context, container, &error) < 0);
	ASSERT_FAILS(FAILED, "There is no context or no container",
		     ocre_context_remove_container(context, NULL, &error) < 0);

	ASSERT_SUCCEEDS(!ocre_context_remove_volume(context, "data", &error));
	ASSERT_FAILS(NOT_FOUND, "Volume 'data' does not exist",
		     ocre_context_remove_volume(context, "data", &error) < 0);
	ASSERT_FAILS(FAILED, "There is no context or no name", ocre_context_remove_volume(context, NULL, &error) < 0);

	ASSERT_SUCCEEDS(!ocre_context_remove_image(context, "image.wasm", &error));
	ASSERT_FAILS(NOT_FOUND, "Image 'image.wasm:latest' does not exist",
		     ocre_context_remove_image(context, "image.wasm", &error) < 0);
	ASSERT_FAILS(FAILED, "There is no context or no name", ocre_context_remove_image(context, NULL, &error) < 0);
}

static void test_life(void)
{
	int status;
	struct ocre_container *c = create_container("c");

	ASSERT_FAILS(NOT_RUNNING, "Container 'c' has not started", ocre_container_wait(c, &status, -1, &error) < 0);
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running", ocre_container_stop(c, &error));
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running", ocre_container_kill(c, &error));
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running", ocre_container_pause(c, &error));
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not paused", ocre_container_unpause(c, &error));

	ASSERT_SUCCEEDS(!ocre_container_start(c, &error));
	ASSERT_FAILS(IN_USE, "Container 'c' is already running", ocre_container_start(c, &error));
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not paused", ocre_container_unpause(c, &error));

	ASSERT_SUCCEEDS(!ocre_container_pause(c, &error));
	ASSERT_FAILS(IN_USE, "Container 'c' is paused", ocre_container_start_and_wait(c, &status, -1, &error));
	ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running", ocre_container_pause(c, &error));
	ASSERT_SUCCEEDS(!ocre_container_unpause(c, &error));

	ASSERT_SUCCEEDS(!ocre_container_stop(c, &error));
	ASSERT_SUCCEEDS(!ocre_container_kill(c, &error));
	ASSERT_SUCCEEDS(!ocre_container_wait(c, &status, -1, &error));
	ASSERT_SUCCEEDS(!ocre_container_start_and_wait(c, &status, -1, &error));
}

static void test_life_with_problems_of_the_runtime(void)
{
	struct ocre_container *c = start_container("c");

	fake.pause_result = -1;
	ASSERT_FAILS(FAILED, "The runtime engine failed to pause container 'c'", ocre_container_pause(c, &error));
	fake.pause_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(c, NULL));
	fake.unpause_result = -1;
	ASSERT_FAILS(FAILED, "The runtime engine failed to unpause container 'c'", ocre_container_unpause(c, &error));
	fake.unpause_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(c, NULL));

	const struct ocre_container_args args = {.runtime = "fake/minimal"};
	struct ocre_container *minimal;

	ASSERT_SUCCEEDS((minimal = create("image.wasm", "minimal", &args)));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(minimal, NULL));
	ASSERT_FAILS(FAILED, "Container 'minimal' does not support stop", ocre_container_stop(minimal, &error));
	ASSERT_FAILS(FAILED, "Container 'minimal' does not support pause", ocre_container_pause(minimal, &error));
}

static void test_start_failure(void)
{
	char text[160];
	const struct ocre_container_args args = {.auto_remove = true};
	struct ocre_container *c = create_container("c");

	snprintf(text, sizeof(text), "%s: %s",
		 "Failed to create the thread of the container, probably there is not enough memory", strerror(EAGAIN));
	pthread_create_fails = true;
	ASSERT_FAILS(FAILED, text, ocre_container_start(c, &error));

	/* The text is still there after the container has removed itself */

	ASSERT_SUCCEEDS((c = create("image.wasm", "removed", &args)));
	ASSERT_FAILS(FAILED, text, ocre_container_start(c, &error));
	ASSERT_FAILS(NOT_FOUND, "Container 'removed' does not exist",
		     !ocre_context_get_container_by_id(context, "removed", &error));
}

/* This is not a failure */
static void test_cancelled(void)
{
	int ends[2];
	struct ocre_container *c;

#ifdef __ZEPHYR__ /* It has no pipes */
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, ends));
#else
	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
#endif
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
	close(ends[1]);

	c = ocre_context_create_container(context, "image.wasm", "c", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(c);
	ASSERT_SUCCEEDS(ocre_container_start_and_wait(c, NULL, ends[0], &error) == 1);
	ASSERT_SUCCEEDS(ocre_container_wait(c, NULL, ends[0], &error) == 1);
	close(ends[0]);
}

/* On Linux, the logs are not in the library. For a platform that keeps them in memory, check container_log.c. */
static void test_output(void)
{
	struct ocre_container *c = start_container("c");

#ifndef OCRE_TEST_BOARD_DIRECTORY
	ASSERT_FAILS(FAILED, "Container 'c' does not have logs", ocre_container_logs(c, false, -1, 1, 2, &error) < 0);
	ASSERT_FAILS(FAILED, "Container 'c' does not have logs", ocre_container_attach(c, 0, 1, 2, NULL, &error) < 0);
#endif
	ASSERT_FAILS(FAILED, "Invalid keys 'x-y'. They are for example 'ctrl-x,d'",
		     ocre_container_attach(c, 0, 1, 2, "x-y", &error) < 0);
}

static void test_no_container(void)
{
	static const char text[] = "There is no container";

	ASSERT_FAILS(FAILED, text, ocre_container_start(NULL, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_start_and_wait(NULL, NULL, -1, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_pause(NULL, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_unpause(NULL, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_stop(NULL, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_kill(NULL, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_wait(NULL, NULL, -1, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_logs(NULL, false, -1, 1, 2, &error) < 0);
	ASSERT_FAILS(FAILED, text, ocre_container_attach(NULL, 0, 1, 2, NULL, &error) < 0);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_set_and_clear);
	RUN_TEST(test_null);
	RUN_TEST(test_add_line);
	RUN_TEST(test_first_reason);
	RUN_TEST(test_invalid_code);
	RUN_TEST(test_long_text);
	RUN_TEST(test_control_characters);
	RUN_TEST(test_without_memory);
	RUN_TEST(test_context);
	RUN_TEST(test_create);
	RUN_TEST(test_create_with_the_reason_of_the_runtime);
	RUN_TEST(test_create_without_memory);
	RUN_TEST(test_get);
	RUN_TEST(test_lists);
	RUN_TEST(test_remove);
	RUN_TEST(test_life);
	RUN_TEST(test_life_with_problems_of_the_runtime);
	RUN_TEST(test_start_failure);
	RUN_TEST(test_cancelled);
	RUN_TEST(test_output);
	RUN_TEST(test_no_container);
	return UNITY_END();
}
