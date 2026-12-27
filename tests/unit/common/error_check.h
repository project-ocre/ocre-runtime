/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_ERROR_CHECK_H
#define OCRE_TEST_ERROR_CHECK_H

#include <string.h>

#include <unity.h>

#include <ocre/error.h>

/*
 * For the functions that tell the reason of a failure in their last parameter. The call is an expression that is true
 * if the function did what the test expects, and that has &error as this parameter. There is garbage in the structure
 * before each call, because the caller does not have to initialize it.
 */

static struct ocre_error error;

#define ASSERT_SUCCEEDS(call)                                                                                          \
	do {                                                                                                           \
		memset(&error, 0xa5, sizeof(error));                                                                   \
		TEST_ASSERT_TRUE_MESSAGE(call, #call);                                                                 \
		TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_ERROR_NONE, error.code, #call);                                     \
		TEST_ASSERT_NULL_MESSAGE(error.text, #call);                                                           \
	} while (0)

#define ASSERT_FAILS(expected_code, expected_text, call)                                                               \
	do {                                                                                                           \
		memset(&error, 0xa5, sizeof(error));                                                                   \
		TEST_ASSERT_TRUE_MESSAGE(call, #call);                                                                 \
		TEST_ASSERT_EQUAL_STRING_MESSAGE(expected_text, error.text, #call);                                    \
		TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_ERROR_##expected_code, error.code, #call);                          \
		ocre_error_clear(&error);                                                                              \
	} while (0)

#endif /* OCRE_TEST_ERROR_CHECK_H */
