/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/key.h>

#include "fail_alloc.h"
#include "skipped.h"

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define PATH OCRE_TEST_BOARD_DIRECTORY "/test.key"
#else
#define PATH "./test.key"
#endif

/* These are only examples. No device has them. */
#define ZEROS "0000000000000000000000000000000000000000000000000000000000000000"
#define ONES  "11111111111111111111111111111111111111111111111111111111111111Ff"

static struct ocre_platform_tls_key key;
static struct ocre_error error;

void setUp(void)
{
	memset(&key, 0xaa, sizeof(key));
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_error_clear(&error);
	unlink(PATH);
}

static void write_file(const char *text, size_t len)
{
	unlink(PATH);

	const int fd = open(PATH, O_WRONLY | O_CREAT | O_EXCL, 0600);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(len, write(fd, text, len));
	close(fd);
}

static void check_error(const char *text, const char *name, const char *message)
{
	write_file(text, strlen(text));
	TEST_ASSERT_EQUAL_INT_MESSAGE(-1, ocre_ipc_key_read(PATH, name, &key, &error), text);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(message, error.text, text);

	/* Nothing of the file is in the message, and nothing is left in the memory of the caller */

	TEST_ASSERT_NULL(strstr(error.text, "1111"));
	TEST_ASSERT_NULL(strstr(error.text, "0000"));
	TEST_ASSERT_EACH_EQUAL_UINT8(0, key.key, sizeof(key.key));
	ocre_error_clear(&error);
}

static void test_one_key(void)
{
	static const char text[] = "# My laptop\n\nmy-laptop:" ONES "\n";

	write_file(text, strlen(text));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, NULL, &key, &error));
	TEST_ASSERT_EQUAL_STRING("my-laptop", key.name);
	TEST_ASSERT_EACH_EQUAL_UINT8(0x11, key.key, sizeof(key.key) - 1);
	TEST_ASSERT_EQUAL_UINT8(0xff, key.key[sizeof(key.key) - 1]);
	ocre_ipc_key_clear(&key);
	TEST_ASSERT_EACH_EQUAL_UINT8(0, &key, sizeof(key));

	/* Without a line feed at the end */

	write_file("a:" ONES, 2 + 64);
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, NULL, &key, &error));
	TEST_ASSERT_EQUAL_STRING("a", key.name);
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, NULL, NULL, NULL));
}

static void test_several_keys(void)
{
	static const char text[] = "a:" ZEROS "\nab:" ONES "\nA.b_c-1:" ZEROS "\n";

	write_file(text, strlen(text));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, "ab", &key, &error));
	TEST_ASSERT_EQUAL_STRING("ab", key.name);
	TEST_ASSERT_EQUAL_UINT8(0x11, key.key[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, "a", &key, &error));
	TEST_ASSERT_EQUAL_UINT8(0, key.key[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, "A.b_c-1", &key, &error));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_key_read(PATH, "b", &key, &error));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_key_read(PATH, "", &key, &error));
	TEST_ASSERT_NULL(error.text);

	/* The daemon can have them, but a client cannot choose */

	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, NULL, NULL, &error));
	check_error(text, NULL, "The key file '" PATH "' has more than one key");
}

/* The user changes the file while somebody is connected */
static void test_check(void)
{
	static const char other[] = "b:" ONES "\na:" ZEROS "\n";
	static const char removed[] = "b:" ONES "\n";
	static const char changed[] = "a:" ONES "\n";

	write_file(other, strlen(other));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, "a", &key, &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_check(PATH, &key, &error));
	write_file(removed, strlen(removed));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_key_check(PATH, &key, &error));
	write_file(changed, strlen(changed));
	TEST_ASSERT_EQUAL_INT(1, ocre_ipc_key_check(PATH, &key, &error));
	TEST_ASSERT_NULL(error.text);
	unlink(PATH);
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_check(PATH, &key, &error));
	TEST_ASSERT_EQUAL_STRING("Failed to open the key file '" PATH "': No such file or directory", error.text);

	/* The key of the caller is still there */

	TEST_ASSERT_EQUAL_STRING("a", key.name);
	TEST_ASSERT_EACH_EQUAL_UINT8(0, key.key, sizeof(key.key));
}

static void test_invalid(void)
{
	static const char *const lines[] = {
		":" ONES,
		ONES,
		"a:" ONES "1",
		"a:1111",
		"a: " ONES,
		"a:" ONES " ",
		"a:" ONES "\r",
		" a:" ONES,
		"a b:" ONES,
		"a:g" ONES,
		"my key:" ONES,
		"a::" ONES,
		"\xc3\xa4:" ONES,
		"a:x111111111111111111111111111111111111111111111111111111"
		"11111111",
	};
	char text[300];

	for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
		snprintf(text, sizeof(text), "ok:" ONES "\n#\n%s\n", lines[i]);
		check_error(text, "a",
			    "Line 3 of the key file '" PATH
			    "' is not valid. It has to be NAME:KEY, and the key has 64 hexadecimal digits");
	}

	/* The name is as long as possible, and one more */

	memset(text, 'n', OCRE_PLATFORM_TLS_NAME_MAX + 1);
	strcpy(text + OCRE_PLATFORM_TLS_NAME_MAX, ":" ONES);
	write_file(text, strlen(text));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, NULL, &key, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_NAME_MAX, strlen(key.name));
	text[OCRE_PLATFORM_TLS_NAME_MAX] = 'n';
	strcpy(text + OCRE_PLATFORM_TLS_NAME_MAX + 1, ":" ONES);
	check_error(text, NULL,
		    "Line 1 of the key file '" PATH
		    "' is not valid. It has to be NAME:KEY, and the key has 64 hexadecimal digits");
}

static void test_invalid_files(void)
{
	const size_t size = 8194;
	char *large = calloc(1, size);

	TEST_ASSERT_NOT_NULL(large);
	check_error("", NULL, "The key file '" PATH "' has no key");
	check_error("# a:" ONES "\n", NULL, "The key file '" PATH "' has no key");
	memset(large, '#', size - 1);
	check_error(large, NULL, "The key file '" PATH "' is too large, or it is not a text");
	free(large);
	write_file("a\0b", 3);
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_read(PATH, NULL, &key, NULL));
	unlink(PATH);
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_read(PATH, NULL, &key, &error));
	TEST_ASSERT_EQUAL_STRING("Failed to open the key file '" PATH "': No such file or directory", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_read("/", NULL, &key, &error));

	write_file("a:" ONES, 66);
	fail_alloc_start(1);
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_read(PATH, NULL, &key, NULL));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

#ifndef OCRE_TEST_BOARD_DIRECTORY
static void test_permissions(void)
{
	static const mode_t modes[] = {0640, 0604, 0620, 0602, 0610, 0601, 0644};

	write_file("a:" ONES, 66);

	for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		TEST_ASSERT_EQUAL_INT(0, chmod(PATH, modes[i]));
		TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_read(PATH, NULL, &key, &error));
		TEST_ASSERT_EQUAL_STRING("The key file '" PATH
					 "' is not safe. It has to belong to you or to root, and nobody else may read "
					 "it. Try 'chmod 600 " PATH "'",
					 error.text);
		ocre_error_clear(&error);
	}

	TEST_ASSERT_EQUAL_INT(0, chmod(PATH, 0400));
	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_key_read(PATH, NULL, &key, &error));

	/* Somebody else could change it. Only root can prepare this. */

	if (!geteuid()) {
		TEST_ASSERT_EQUAL_INT(0, chown(PATH, 12345, -1));
		TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_key_read(PATH, NULL, &key, NULL));
	}
}
#else
SKIPPED_TEST(test_permissions, "A board has only one user, so the permissions of the file do not matter")
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_one_key);
	RUN_TEST(test_several_keys);
	RUN_TEST(test_check);
	RUN_TEST(test_invalid);
	RUN_TEST(test_invalid_files);
	RUN_TEST(test_permissions);
	return UNITY_END();
}
