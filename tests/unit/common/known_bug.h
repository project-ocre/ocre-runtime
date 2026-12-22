/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_KNOWN_BUG_H
#define OCRE_TEST_KNOWN_BUG_H

#include <stdlib.h>
#include <string.h>

#include <unity.h>

/**
 * Must be the first line of a test that fails because of a bug that is not fixed yet. The test is ignored, and the
 * reason is in the results. When the bug is fixed, remove this line.
 *
 * To run it anyway, set the environment variable OCRE_TEST_KNOWN_BUG to the name of the test. Some of them crash or
 * never finish.
 */
#define KNOWN_BUG(reason)                                                                                              \
	do {                                                                                                           \
		const char *known_bug_name = getenv("OCRE_TEST_KNOWN_BUG");                                            \
		if (!known_bug_name || strcmp(known_bug_name, __func__)) {                                             \
			TEST_IGNORE_MESSAGE(reason);                                                                   \
		}                                                                                                      \
	} while (0)

#endif /* OCRE_TEST_KNOWN_BUG_H */
