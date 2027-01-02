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

struct ocre_oci_info;

/** @brief Reset the fake runtime engine, create a temporary directory, and initialize Ocre with the minimal fake
 * runtime engine
 */
void ocre_fixture_set_up(void);

/** @brief Deinitialize Ocre and check that it used the runtime engine correctly */
void ocre_fixture_tear_down(void);

/**
 * @brief Store an image, as if it was loaded
 *
 * @param workdir The working directory of a context
 * @param name The name of the image. The fixture has already stored "image.wasm".
 * @param info What it needs. Its program and its layer are set here if they are NULL. NULL for an image without
 * settings.
 *
 * @return The digest. It is valid until the next call.
 */
const char *store_image(const char *workdir, const char *name, const struct ocre_oci_info *info);

/** @brief The path of the program of an image of store_image(), as in tmp_path() */
const char *stored_program(const char *name);

/**
 * @brief Create the directory with the settings of the registries and the trusted keys, for all the contexts
 *
 * On Linux, it is relative to the current directory in this build, which changes to the temporary directory until
 * ocre_fixture_tear_down(). On a board, it is the working directory of the context.
 */
void config_directory_create(void);

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define CONFIG_DIRECTORY  tmp_dir
#define CONFIG_FILE(name) name
#else
#define CONFIG_DIRECTORY  "src/ocre/etc/ocre"	    /**< For the functions that want the directory */
#define CONFIG_FILE(name) CONFIG_DIRECTORY "/" name /**< For the functions of files.h */
#endif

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

/** @brief A text with the reason of an error, such as "Failed: No such file". Each system has its own names for them.
 * It is valid until the next call.
 */
const char *with_reason(const char *text, int error);

/** How many times a test does something with a new container. On a board, there is only memory for a few of them. */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define CONTAINER_ROUNDS(count) ((count) < FAKE_CONTAINERS - 4 ? (count) : FAKE_CONTAINERS - 4)
#else
#define CONTAINER_ROUNDS(count) (count)
#endif

#define WAIT_FAILED  (-1000)
#define WAIT_NOTHING (-2000) /**< ocre_container_wait() succeeded, but did not give the exit code */

/** Wait for the container and check its exit code */
#define ASSERT_EXIT_CODE(expected, container)                                                                          \
	do {                                                                                                           \
		int exit_code_ = WAIT_NOTHING;                                                                         \
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &exit_code_, -1, NULL));                       \
		TEST_ASSERT_EQUAL_INT(expected, exit_code_);                                                           \
	} while (0)

#define ASSERT_STATUS(expected, container)                                                                             \
	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_##expected, ocre_container_get_status(container))

#endif /* OCRE_TEST_OCRE_FIXTURE_H */
