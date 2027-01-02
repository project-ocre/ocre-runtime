/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_BOARD_TEST_H
#define OCRE_TEST_BOARD_TEST_H

/* For tests/system/unit.c. The compiler includes this file before each test. All of them are in one program, so there
 * is only one result for all of them.
 */

#include <unity.h>

#undef UNITY_BEGIN
#undef UNITY_END
#define UNITY_BEGIN() UnitySetTestFile(__FILE__)
#define UNITY_END()   0

#endif /* OCRE_TEST_BOARD_TEST_H */
