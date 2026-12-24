/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef VOLUMES_H
#define VOLUMES_H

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
char **ocre_util_volumes_resolve(const char *volumes_dir, const char **mounts);

#endif /* VOLUMES_H */
