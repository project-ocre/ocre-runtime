/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>
#include <string.h>

#include <ocre/error.h>

#include <unity.h>

#include "../../../../src/ocre/oci/info.h"
#include "../../../../src/ocre/oci/settings.h"
#include "../../../../src/ocre/util/string_array.h"

#define LIST(...) ((char *[]){__VA_ARGS__, NULL})

static struct ocre_oci_info info;
static struct ocre_error error;
static char **result;

void setUp(void)
{
	info = (struct ocre_oci_info){.program = "hello.wasm"};
	error = (struct ocre_error){0};
	result = NULL;
}

void tearDown(void)
{
	ocre_util_string_array_free(result);
	ocre_error_clear(&error);
}

static void check(char **expected)
{
	size_t i = 0;

	TEST_ASSERT_NOT_NULL_MESSAGE(result, error.text);

	for (; expected[i]; i++) {
		TEST_ASSERT_EQUAL_STRING(expected[i], result[i]);
	}

	TEST_ASSERT_NULL(result[i]);
}

static void arguments_with(const char *image, const char *entrypoint, char **given)
{
	ocre_util_string_array_free(result);
	ocre_error_clear(&error);
	result = ocre_oci_arguments(&info, image, entrypoint, (const char *const *)given, &error);
}

static void arguments(const char *image, char **given)
{
	arguments_with(image, NULL, given);
}

static void environment(char **given)
{
	ocre_util_string_array_free(result);
	result = ocre_oci_environment(&info, (const char *const *)given, &error);
}

static void test_entrypoint(void)
{
	info.entrypoint = LIST("/hello.wasm", "-v");
	arguments("hello", NULL);
	check(LIST("/hello.wasm", "-v"));

	arguments("hello", LIST("--port", "90"));
	check(LIST("/hello.wasm", "-v", "--port", "90"));
}

/* The arguments of the user replace all of CMD. An empty list is the same as none. */

static void test_entrypoint_and_cmd(void)
{
	info.entrypoint = LIST("/hello.wasm");
	info.command = LIST("--port", "80");
	arguments("hello", NULL);
	check(LIST("/hello.wasm", "--port", "80"));

	arguments("hello", (char *[]){NULL});
	check(LIST("/hello.wasm", "--port", "80"));

	arguments("hello", LIST("-x"));
	check(LIST("/hello.wasm", "-x"));

	arguments("hello", LIST(""));
	check(LIST("/hello.wasm", ""));
}

static void check_refused(const char *message)
{
	TEST_ASSERT_NULL(result);
	TEST_ASSERT_EQUAL_STRING(message, error.text);
}

#define NO_PROGRAM "There is no program to run. Without an entrypoint, the first argument is the program"

/* As in Docker, the arguments replace all of it, also the program */

static void test_only_cmd(void)
{
	info.command = LIST("/hello.wasm", "--port", "80");
	arguments("hello", NULL);
	check(LIST("/hello.wasm", "--port", "80"));

	arguments("hello", LIST("/other.wasm", "-v"));
	check(LIST("/other.wasm", "-v"));

	arguments("hello", LIST("", "-v"));
	check_refused(NO_PROGRAM);
}

/* CMD is for the program of the image, so another one does not get it */

static void test_other_entrypoint(void)
{
	info.entrypoint = LIST("/hello.wasm", "-a");
	info.command = LIST("--port", "80");
	arguments_with("hello", "/other.wasm", NULL);
	check(LIST("/other.wasm"));
	arguments_with("hello", "/other.wasm", LIST("-v", "x"));
	check(LIST("/other.wasm", "-v", "x"));

	info.entrypoint = NULL;
	info.command = LIST("/hello.wasm");
	arguments_with("hello", "/other.wasm", NULL);
	check(LIST("/other.wasm"));
}

static void test_no_entrypoint(void)
{
	info.entrypoint = LIST("/hello.wasm");
	info.command = LIST("/hello.wasm", "80");
	arguments_with("hello", "", LIST("/other.wasm", "-v"));
	check(LIST("/other.wasm", "-v"));
	arguments_with("hello", "", NULL);
	check_refused(NO_PROGRAM);
	arguments_with("hello", "", LIST(""));
	check_refused(NO_PROGRAM);
}

static void test_artifact(void)
{
	static const char *const names[][2] = {
		{"ghcr.io/user/hello:1.0", "hello"},
		{"localhost:5000/hello", "hello"},
		{"hello", "hello"},
		{"hello:1.0", "hello"},
		{"ghcr.io/user/hello@sha256:00", "hello"},
		{"ghcr.io/user/hello:1.0@sha256:00", "hello"},
	};

	info.program = NULL;

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		arguments(names[i][0], NULL);
		check(LIST((char *)names[i][1]));
	}

	arguments("hello", LIST("-v", "x"));
	check(LIST("hello", "-v", "x"));

	arguments_with("hello", "/other.wasm", NULL);
	check_refused("The image has only one program, so it is not possible to choose another one");
	arguments_with("hello", "", LIST("/other.wasm"));
	check_refused("The image has only one program, so it is not possible to choose another one");
}

static void test_environment(void)
{
	environment(NULL);
	check((char *[]){NULL});

	environment(LIST("A=1"));
	check(LIST("A=1"));

	info.environment = LIST("PATH=/bin", "A=1", "AB=2");
	environment(NULL);
	check(LIST("PATH=/bin", "A=1", "AB=2"));

	environment(LIST("A=x=y", "B=3", "PATH="));
	check(LIST("PATH=", "A=x=y", "AB=2", "B=3"));
}

/* Without a value, the container does not have it. */

static void test_environment_without_value(void)
{
	info.environment = LIST("A=1", "AB=2", "C=3");
	environment(LIST("A"));
	check(LIST("AB=2", "C=3"));

	environment(LIST("C", "missing", "AB", "A"));
	check((char *[]){NULL});

	environment(LIST("B=1", "B", "C", "C=4"));
	check(LIST("A=1", "AB=2", "C=4"));
}

/* The last one counts, also inside of one list. A name is compared completely. */

static void test_environment_twice(void)
{
	info.environment = LIST("A=1", "A=2");
	environment(LIST("B=1", "AA=1", "a=1", "B=2"));
	check(LIST("A=2", "B=2", "AA=1", "a=1"));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_entrypoint);
	RUN_TEST(test_entrypoint_and_cmd);
	RUN_TEST(test_only_cmd);
	RUN_TEST(test_other_entrypoint);
	RUN_TEST(test_no_entrypoint);
	RUN_TEST(test_artifact);
	RUN_TEST(test_environment);
	RUN_TEST(test_environment_without_value);
	RUN_TEST(test_environment_twice);
	return UNITY_END();
}
