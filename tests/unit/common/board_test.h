/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_BOARD_TEST_H
#define OCRE_TEST_BOARD_TEST_H

/* For tests/system/unit.c. The compiler includes this file before each test. BOARD_TEST is the name of the test. */

#define BOARD_TEST_JOIN_(a, b) a##b
#define BOARD_TEST_JOIN(a, b)  BOARD_TEST_JOIN_(a, b)

/* They are together in one program */

#define main		       BOARD_TEST_JOIN(BOARD_TEST, _main)
#define setUp		       BOARD_TEST_JOIN(BOARD_TEST, _set_up)
#define tearDown	       BOARD_TEST_JOIN(BOARD_TEST, _tear_down)

#include <unity.h>

/* And there is only one result for all of them */

#undef UNITY_BEGIN
#undef UNITY_END
#define UNITY_BEGIN() UnitySetTestFile(__FILE__)
#define UNITY_END()   0

int main(void);

#endif /* OCRE_TEST_BOARD_TEST_H */
