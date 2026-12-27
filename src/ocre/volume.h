/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef VOLUME_H
#define VOLUME_H

#include <stdbool.h>

struct ocre_error;

/** Where the volumes are, in the working directory */
#define OCRE_VOLUMES_DIR "volumes"

/**
 * Check if a volume is in the mounts of a container
 *
 * @param mounts NULL-terminated array of mounts, with the names of the volumes. Can be NULL.
 * @param name The name of the volume
 */
bool ocre_volume_is_in_mounts(char *const *mounts, const char *name);

/**
 * List the volumes. Check ocre_context_get_volumes()
 *
 * @param workdir The working directory
 */
int ocre_volume_list(const char *workdir, void (*callback)(void *arg, const char *name), void *arg,
		     struct ocre_error *error);

/**
 * Remove a volume and all the files in it. The caller must make sure that no container uses it.
 *
 * @param workdir The working directory
 * @param name The name of the volume
 * @param error Why it failed. Can be NULL.
 * @return 0 on success, -1 on error, also if there is no such volume
 */
int ocre_volume_remove(const char *workdir, const char *name, struct ocre_error *error);

#endif /* VOLUME_H */
