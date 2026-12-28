/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* A firmware without encryption. Nothing there may look as if a connection was protected. */

#include <errno.h>
#include <string.h>

#include <unity.h>

#include <ocre/platform/tls.h>

void setUp(void)
{
	errno = 0;
}

void tearDown(void)
{
}

static int find(void *arg, const char *name, struct ocre_platform_tls_key *key)
{
	(void)arg;
	(void)name;
	(void)key;
	TEST_FAIL_MESSAGE("There is no encryption that needs a key");

	return -1;
}

static void test_open(void)
{
	const struct ocre_platform_tls_key key = {.name = "test"};

	TEST_ASSERT_NULL(ocre_platform_tls_open(0, &key, NULL, NULL));
	TEST_ASSERT_NULL(ocre_platform_tls_open(0, NULL, find, NULL));
}

static void test_never_ready(void)
{
	char data[4] = "abc";

	TEST_ASSERT_EQUAL_INT(OCRE_PLATFORM_TLS_FAILED, ocre_platform_tls_handshake(NULL));
	TEST_ASSERT_FALSE(ocre_platform_tls_has_data(NULL));

	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_tls_receive(NULL, data, sizeof(data)));
	TEST_ASSERT_EQUAL_INT(ENOTSUP, errno);
	TEST_ASSERT_EQUAL_STRING("abc", data);

	errno = 0;
	TEST_ASSERT_EQUAL_INT(-1, ocre_platform_tls_send(NULL, data, sizeof(data)));
	TEST_ASSERT_EQUAL_INT(ENOTSUP, errno);
}

/* As after a failure of ocre_platform_tls_open() */
static void test_close(void)
{
	ocre_platform_tls_shutdown(NULL);
	ocre_platform_tls_close(NULL);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_open);
	RUN_TEST(test_never_ready);
	RUN_TEST(test_close);

	return UNITY_END();
}
