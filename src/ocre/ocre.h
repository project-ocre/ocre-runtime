/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>

/* The settings of a container, in its directory. With them, it can be loaded by another process. */
#define OCRE_CONTAINER_CONFIG_FILE "config"

const struct ocre_runtime_vtable *ocre_get_runtime(const char *name);

/* Creates the working directory, and the directories of the images and of the containers in it, if they do not exist.
 * Returns 0 on success.
 */
int ocre_populate_context_workdir(const char *working_directory);

/* Removes what is left in the working directory from the containers of processes that did not exit cleanly. The
 * containers with saved settings are kept. Nobody else can be using the directory. Returns 0 on success.
 */
int ocre_delete_container_workdirs(const char *working_directory);
