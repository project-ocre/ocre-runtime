/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_OCRE_FIXTURE_H
#define OCRE_TEST_OCRE_FIXTURE_H

#include <stdbool.h>

#include <unity.h>

#include <ocre/ocre.h>

#include "fail_alloc.h"
#include "fake_runtime.h"
#include "files.h"
#include "known_bug.h"
#include "worker.h"

/** The working directory of this context is the temporary directory */
extern struct ocre_context *context;

/** @brief Reset the fake runtime engine, create a temporary directory, and initialize Ocre with the minimal fake
 * runtime engine
 */
void ocre_fixture_set_up(void);

/** @brief Deinitialize Ocre and check that it used the runtime engine correctly */
void ocre_fixture_tear_down(void);

/** @brief Create a detached container without arguments */
struct ocre_container *create_container(const char *id);

/** @brief Create a detached container without arguments, and start it */
struct ocre_container *start_container(const char *id);

/** @brief Make the container exit, and wait for it */
void finish_container(struct ocre_container *container, struct fake_container *f);

/** @brief ocre_container_wait() as a worker. Returns the exit code of the container, or WAIT_FAILED. */
int wait_worker(void *container);

/** @brief ocre_container_start() as a worker */
int start_worker(void *container);

#define WAIT_FAILED  (-1000)
#define WAIT_NOTHING (-2000) /**< ocre_container_wait() succeeded, but did not give the exit code */

/** Wait for the container and check its exit code */
#define ASSERT_EXIT_CODE(expected, container)                                                                          \
	do {                                                                                                           \
		int exit_code_ = WAIT_NOTHING;                                                                         \
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &exit_code_));                                 \
		TEST_ASSERT_EQUAL_INT(expected, exit_code_);                                                           \
	} while (0)

#define ASSERT_STATUS(expected, container)                                                                             \
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_##expected, ocre_container_get_status(container))

#endif /* OCRE_TEST_OCRE_FIXTURE_H */
