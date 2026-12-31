/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_INTERNAL_H
#define OCRE_INTERNAL_H

#include <stdint.h>
#include <time.h>

#include <ocre/ocre.h>

/** Where the containers are, in the working directory. The volumes are in volume.h. */
#define OCRE_CONTAINERS_DIR	   "containers"

/** Where the images are, in the working directory */
#define OCRE_IMAGES_DIR		   "images"

/** The settings of a container, in its directory. With them, it can be loaded by another process. */
#define OCRE_CONTAINER_CONFIG_FILE "config"

/**
 * @brief Get the time in milliseconds since some moment in the past
 *
 * Changing the date of the device does not change it.
 */
static inline int64_t ocre_now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/**
 * @brief Find a runtime engine by its name
 *
 * This and the next two functions also work before ocre_initialize(). Then they only know the included runtime engine,
 * which cannot run anything yet.
 *
 * @return The runtime engine, or NULL if none has this name, or if the name is NULL
 */
const struct ocre_runtime_vtable *ocre_get_runtime(const char *name);

/**
 * @brief Choose the runtime engine for a program: the first one that runs it
 *
 * @param platform The platform of the program
 * @param aot The format of a compiled program, or NULL
 * @param error Which ones there are. Can be NULL. This does not empty it. Check ocre_error_set().
 *
 * @return The runtime engine, or NULL if there is none
 */
const struct ocre_runtime_vtable *ocre_choose_runtime(const char *platform, const char *aot, struct ocre_error *error);

/**
 * @brief Get the platforms and the formats of compiled programs of all the runtime engines, in their order
 *
 * @param[out] platforms Ends with NULL. Free it with ocre_util_string_array_free(), also after a failure.
 * @param[out] formats The same
 *
 * @return 0 on success, negative if there is no memory
 */
int ocre_get_platforms(char ***platforms, char ***formats);

/**
 * @brief Create the working directory, and the directories of the images and of the containers in it, if they do not
 * exist
 *
 * @param error Why it failed. Can be NULL. This does not empty it. Check ocre_error_set().
 *
 * @return 0 on success
 */
int ocre_populate_context_workdir(const char *working_directory, struct ocre_error *error);

/**
 * @brief Remove what is left in the working directory from the containers of processes that did not exit cleanly
 *
 * The containers with saved settings are kept. Nobody can create a container at the same time, but one that ends can
 * remove itself. This function only exists with
 * CONFIG_OCRE_FILESYSTEM.
 *
 * @return 0 on success
 */
int ocre_delete_container_workdirs(const char *working_directory);

#endif /* OCRE_INTERNAL_H */
