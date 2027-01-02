/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_BOARD_WRAP_H
#define OCRE_TEST_BOARD_WRAP_H

/**
 * @brief From now on, use the functions that this test replaces
 *
 * Only for tests/system/unit.c. The list is unit_tests.py.
 *
 * @param test The name of the test, or NULL for the real functions
 */
void board_wrap_start(const char *test);

#endif /* OCRE_TEST_BOARD_WRAP_H */
