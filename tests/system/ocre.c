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

#include "apps/image.h"
#include "apps/shared_heap_wasm.h"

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

	struct ocre_context *main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* We can also destroy the main_ctx */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
}

void test_ocre_create_provided_context(void)
{
	/* Creating the other context should work */

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH, NULL);
	TEST_ASSERT_NOT_NULL(other_ctx);

	/* We can also destroy the other context */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}

void test_ocre_create_two_contexts(void)
{
	/* Creating the main context should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Creating the other context should work */

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH, NULL);
	TEST_ASSERT_NOT_NULL(other_ctx);

	/* We can also destroy the main_ctx */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));

	/* We can also destroy the other context */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}

void test_ocre_create_context_twice(void)
{
	/* Creating the context once should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Trying to create another context with the same workdir should fail */

	TEST_ASSERT_NULL(ocre_create_context(NULL, NULL));

	/* We can also destroy the main_ctx */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
}

void test_ocre_create_context_no_cleanup(void)
{
	/* Creating the context once should work */

	struct ocre_context *main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Do not cleanup the context. ocre_deinitialize() should do it for us */
}

void test_ocre_destroy_null_context(void)
{
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_destroy_context(NULL));
}

void test_ocre_destroy_context_twice(void)
{
	struct ocre_context *main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	/* Only the first one should work */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_destroy_context(main_ctx));

	/* The failure should not prevent others from being created and destroyed */

	main_ctx = ocre_create_context(NULL, NULL);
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

	struct ocre_context *inside_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH ".file/context", NULL);

	TEST_ASSERT_EQUAL_INT(0, unlink(file));

	TEST_ASSERT_NULL(inside_ctx);
}

void test_ocre_create_context_locked(void)
{
	/* The same directory with another name is refused too: where there are no locks for files, such as on Zephyr,
	 * the names are compared.
	 */

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH, NULL);
	TEST_ASSERT_NOT_NULL(other_ctx);

	TEST_ASSERT_NULL(ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH "/.", NULL));

	/* The lock is released with the context */

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));

	other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH "/.", NULL);
	TEST_ASSERT_NOT_NULL(other_ctx);

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}

/* Returns the value that was in the shared heap of the context, and adds one to it */
static int use_shared_heap(struct ocre_context *context)
{
	const char *capabilities[] = {"ocre:shared_heap", NULL};
	const struct ocre_container_args args = {.capabilities = capabilities};
	int status = -1;

	write_image(context, "shared_heap.wasm", shared_heap_wasm, sizeof(shared_heap_wasm));

	struct ocre_container *container =
		ocre_context_create_container(context, "shared_heap.wasm", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_image(context, "shared_heap.wasm");

	return OCRE_WEXITSTATUS(status);
}

void test_ocre_shared_heap_of_each_context(void)
{
	struct ocre_context *main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);

	struct ocre_context *other_ctx = ocre_create_context(OCRE_TEST_OTHER_CONTEXT_PATH, NULL);
	TEST_ASSERT_NOT_NULL(other_ctx);

	/* The containers of a context have the same memory, and the ones of the other context do not */

	TEST_ASSERT_EQUAL_INT(0, use_shared_heap(main_ctx));
	TEST_ASSERT_EQUAL_INT(1, use_shared_heap(main_ctx));
	TEST_ASSERT_EQUAL_INT(0, use_shared_heap(other_ctx));
	TEST_ASSERT_EQUAL_INT(2, use_shared_heap(main_ctx));

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));

	/* A new context has new memory */

	main_ctx = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(main_ctx);
	TEST_ASSERT_EQUAL_INT(0, use_shared_heap(main_ctx));
	TEST_ASSERT_EQUAL_INT(1, use_shared_heap(other_ctx));

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(main_ctx));
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other_ctx));
}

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
	RUN_TEST(test_ocre_create_context_locked);
	RUN_TEST(test_ocre_shared_heap_of_each_context);
	return UNITY_END();
}
