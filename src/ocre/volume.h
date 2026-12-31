/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef VOLUME_H
#define VOLUME_H

#include <stdbool.h>

struct ocre_image_files;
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
 * Create a volume, if it does not exist
 *
 * A new one appears with all its files, or not at all. So another container never sees a part of them. One that exists,
 * but that is still empty, gets the files too. If only a part of them can be moved there, this fails, and the next call
 * for this volume moves the rest first.
 *
 * With files, only one process at a time can do this. The caller has to take care of it. Otherwise, a volume could get
 * the files of two images.
 *
 * @param workdir The working directory
 * @param name The name of the volume
 * @param files Where a new or empty volume gets its files from. NULL to leave it empty.
 * @param path The directory in the image. If there is none, the volume is empty.
 * @param id The ID of the new container. Nobody else can create one with the same ID now.
 * @param error Why it failed. Can be NULL.
 *
 * @return 1 if it is new, 0 if it was already there, -1 on error
 */
int ocre_volume_create(const char *workdir, const char *name, const struct ocre_image_files *files, const char *path,
		       const char *id, struct ocre_error *error);

/**
 * Tell if there is nothing in a volume, or if it does not exist
 *
 * @param workdir The working directory
 * @param name The name of the volume
 *
 * @return false also if this is not known, for example because the directory cannot be opened
 */
bool ocre_volume_is_empty(const char *workdir, const char *name);

/**
 * Complete or remove what is left from volumes that were not complete when the power was lost
 *
 * Nobody can create a container at the same time.
 *
 * @param workdir The working directory
 */
void ocre_volume_clean(const char *workdir);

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
