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

#ifndef CONFIG_OCRE_API
#define OCRE_TEST_NO_OCRE_API
#define OCRE_TEST_OCRE_API_NOT_BUILT
#endif

#include OCRE_TEST_SOURCE
