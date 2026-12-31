/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_BOARD_TEST_H
#define OCRE_TEST_BOARD_TEST_H

/* For tests/system/unit.c. The compiler includes this file before each test. BOARD_TEST is the name of the test. */

#define BOARD_TEST_JOIN_(a, b)		     a##b
#define BOARD_TEST_JOIN(a, b)		     BOARD_TEST_JOIN_(a, b)

/* They are together in one program */

#define main				     BOARD_TEST_JOIN(BOARD_TEST, _main)
#define setUp				     BOARD_TEST_JOIN(BOARD_TEST, _set_up)
#define tearDown			     BOARD_TEST_JOIN(BOARD_TEST, _tear_down)

/* The functions that a test replaces. board_wrap.c calls the ones of the test that runs. */

#define __wrap_ocre_platform_ecdsa_check_key BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_ecdsa_check_key)
#define __wrap_ocre_platform_ecdsa_hash	     BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_ecdsa_hash)
#define __wrap_ocre_platform_ecdsa_verify    BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_ecdsa_verify)
#define __wrap_ocre_platform_random_try	     BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_random_try)
#define __wrap_ocre_platform_sha256_create   BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_sha256_create)
#define __wrap_ocre_platform_sha256_finish   BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_sha256_finish)
#define __wrap_ocre_platform_sha256_update   BOARD_TEST_JOIN(BOARD_TEST, _wrap_ocre_platform_sha256_update)
#define __wrap_pthread_create		     BOARD_TEST_JOIN(BOARD_TEST, _wrap_pthread_create)
#define __wrap_readdir			     BOARD_TEST_JOIN(BOARD_TEST, _wrap_readdir)
#define __wrap_fsync			     BOARD_TEST_JOIN(BOARD_TEST, _wrap_fsync)
#define __wrap_rename			     BOARD_TEST_JOIN(BOARD_TEST, _wrap_rename)
#define __wrap_write			     BOARD_TEST_JOIN(BOARD_TEST, _wrap_write)

#ifdef __NuttX__
#define __real_fsync  __real___wrap_fsync
#define __real_rename __real___wrap_rename
#define __real_write  __real___wrap_write
#endif

#include <unity.h>

/* And there is only one result for all of them */

#undef UNITY_BEGIN
#undef UNITY_END
#define UNITY_BEGIN() UnitySetTestFile(__FILE__)
#define UNITY_END()   0

int main(void);

#endif /* OCRE_TEST_BOARD_TEST_H */
