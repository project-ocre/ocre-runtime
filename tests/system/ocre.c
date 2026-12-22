/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
}

void tearDown(void)
{
	ocre_deinitialize();
}

void test_ocre_create_default_context(void)
{
	/* Creating the main context should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* We can also destroy the main_ctx */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
}

void test_ocre_create_provided_context(void)
{
	/* Creating the other context should work */

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH);
	TEST_ASSERT_NOT_NULL(other_ctx);

	/* We can also destroy the other context */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}

void test_ocre_create_two_contexts(void)
{
	/* Creating the main context should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Creating the other context should work */

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH);
	TEST_ASSERT_NOT_NULL(other_ctx);

	/* We can also destroy the main_ctx */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));

	/* We can also destroy the other context */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}

void test_ocre_create_context_twice(void)
{
	/* Creating the context once should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Trying to create another context with the same workdir should fail */

	TEST_ASSERT_NULL(ocre_create_context(NULL));

	/* We can also destroy the main_ctx */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
}

void test_ocre_create_context_no_cleanup(void)
{
	/* Creating the context once should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Do not cleanup the context. ocre_deinitialize() should do it for us */
}

void test_ocre_destroy_null_context(void)
{
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_destroy_context(NULL));
}

void test_ocre_destroy_context_twice(void)
{
	struct ocre_context *main_ctx = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Only the first one should work */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_destroy_context(main_ctx));

	/* The failure should not prevent others from being created and destroyed */

	main_ctx = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
}

void test_ocre_create_context_inside_file(void)
{
	/* A working directory that cannot be created, because its parent is not a directory */

	const char *const file = OCRE_TEST_OTHER_CONTEXT_PATH ".file";

	/* The functions from stdio.h do not use the filesystem of Zephyr on native_sim */

	int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(0, close(fd));

	struct ocre_context *inside_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH ".file/context");

	TEST_ASSERT_EQUAL_INT(0, unlink(file));

	TEST_ASSERT_NULL(inside_ctx);
}

#ifndef __ZEPHYR__
void test_ocre_create_context_locked(void)
{
	/* The working directory is locked, so the same directory with another name is refused too */

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH);
	TEST_ASSERT_NOT_NULL(other_ctx);

	TEST_ASSERT_NULL(ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH "/."));

	/* The lock is released with the context */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));

	other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH "/.");
	TEST_ASSERT_NOT_NULL(other_ctx);

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}
#endif

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_ocre_create_default_context);
	RUN_TEST(test_ocre_create_provided_context);
	RUN_TEST(test_ocre_create_two_contexts);
	RUN_TEST(test_ocre_create_context_twice);
	RUN_TEST(test_ocre_create_context_no_cleanup);
	RUN_TEST(test_ocre_destroy_null_context);
	RUN_TEST(test_ocre_destroy_context_twice);
	RUN_TEST(test_ocre_create_context_inside_file);
#ifndef __ZEPHYR__
	RUN_TEST(test_ocre_create_context_locked);
#endif
	return UNITY_END();
}
