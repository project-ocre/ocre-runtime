/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* One of the test programs of tests/system. All the programs of NuttX are linked together, so main() needs another
 * name. */

#include <ocre/platform/config.h>

#include "tests.h"

#define main			     ocre_test_suite

#define OCRE_TEST_OTHER_CONTEXT_PATH "/tmp/othercontext"

#ifdef OCRE_TEST_CLIENT

/* The containers are in ocred, so they are still there at the end of a test */

#include <unity.h>

#include "remove_all.h"

#define setUp	 test_setUp
#define tearDown test_tearDown

#include OCRE_TEST_SOURCE

#undef setUp
#undef tearDown

void setUp(void)
{
	test_setUp();
}

void tearDown(void)
{
	test_tearDown();
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, remove_all_containers(), "Failed to remove the containers");
}

#else
#include OCRE_TEST_SOURCE
#endif
