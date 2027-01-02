/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_SKIPPED_H
#define OCRE_TEST_SKIPPED_H

#include <unity.h>

/**
 * A test that cannot run on this system. It is in the results as ignored, with the reason, so everybody can see it. Use
 * it in the #else of the test:
 *
 *	#ifndef __ZEPHYR__
 *	static void test_pipe(void)
 *	{
 *		...
 *	}
 *	#else
 *	SKIPPED_TEST(test_pipe, "Zephyr has no pipes")
 *	#endif
 *
 * The line with RUN_TEST() is always the same. tests/unit/boards.py refuses one that is only there on some systems.
 */
#define SKIPPED_TEST(name, reason)                                                                                     \
	static void name(void)                                                                                         \
	{                                                                                                              \
		TEST_IGNORE_MESSAGE(reason);                                                                           \
	}

#endif /* OCRE_TEST_SKIPPED_H */
