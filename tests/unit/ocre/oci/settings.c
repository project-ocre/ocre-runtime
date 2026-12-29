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

static void arguments(const char *image, char **given)
{
	ocre_util_string_array_free(result);
	result = ocre_oci_arguments(&info, image, (const char *const *)given, &error);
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

/* The first argument would be the program, and not an argument of the one that is there */

static void test_only_cmd(void)
{
	info.command = LIST("/hello.wasm", "--port", "80");
	arguments("hello", NULL);
	check(LIST("/hello.wasm", "--port", "80"));

	arguments("hello", LIST("/other.wasm", "-v"));
	TEST_ASSERT_NULL(result);
	TEST_ASSERT_EQUAL_STRING(
		"The image has no ENTRYPOINT, so '/other.wasm' would be the program, and this Ocre cannot "
		"choose another program of an image. Add to the Containerfile: ENTRYPOINT "
		"[\"/hello.wasm\"]",
		error.text);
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
	RUN_TEST(test_artifact);
	RUN_TEST(test_environment);
	RUN_TEST(test_environment_twice);
	return UNITY_END();
}
