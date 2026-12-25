/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef VOLUME_H
#define VOLUME_H

#include <stdbool.h>

/** Where the volumes are, in the working directory */
#define OCRE_VOLUMES_DIR "volumes"

/**
 * Replace the names of the volumes by their directories
 *
 * The mounts must be valid, in the form "<source>:<destination>". If the source is not an absolute path, it is the name
 * of a volume, and its directory is created if it does not exist.
 *
 * @param volumes_dir The directory where the volumes are. It is created if needed. Can be NULL if there are no volumes.
 * @param mounts NULL-terminated array of mounts
 * @return A copy of the array, to be freed with ocre_util_string_array_free(), or NULL on error
 */
char **ocre_volume_resolve_mounts(const char *volumes_dir, const char **mounts);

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
int ocre_volume_list(const char *workdir, void (*callback)(void *arg, const char *name), void *arg);

/**
 * Remove a volume and all the files in it. The caller must make sure that no container uses it.
 *
 * @param workdir The working directory
 * @param name The name of the volume
 * @return 0 on success, -1 on error, also if there is no such volume
 */
int ocre_volume_remove(const char *workdir, const char *name);

#endif /* VOLUME_H */
