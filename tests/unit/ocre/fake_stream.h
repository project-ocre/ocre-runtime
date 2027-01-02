/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FAKE_STREAM_H
#define OCRE_TEST_FAKE_STREAM_H

#include <stdbool.h>

#include "fake_runtime.h"

/*
 * The file descriptors that call functions, which the platform for Linux does not have. Here, only
 * fake_stream_write() calls them. The test also has to replace ocre_platform_open_stream(), in unit_tests.py.
 */

/** How many were opened since the last fake_stream_reset() */
extern int fake_stream_count;

/** Do not open any other */
extern bool fake_stream_fails;

void fake_stream_reset(void);

/** @brief What happens when the container writes to its standard output (1) or error (2) */
bool fake_stream_write(const struct fake_container *f, int number, const char *text);

/** @brief What the runtime engine gets if it waits until there is space in the standard output (1) or error (2) */
bool fake_stream_wait(const struct fake_container *f, int number, int timeout_ms);

#endif /* OCRE_TEST_FAKE_STREAM_H */
