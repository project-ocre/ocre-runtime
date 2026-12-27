/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_H
#define CONTAINER_H

#include <stdbool.h>
#include <stddef.h>

struct ocre_container;
struct ocre_container_config;
struct ocre_context;
struct ocre_error;

/* The functions here do not empty the structure for the error. Check ocre_error_set(). */

/* config has the settings, as chosen when the container was created. Its image, auto_remove and the policy that was
 * already checked are for the context. stdio has the file descriptors for the standard input, output and error. Each
 * one is the default if it is 0 or negative.
 *
 * saved is for a container that existed before. Then the sources of its mounts do not have to exist yet.
 *
 * If usable is false, this is only the place of a container that was saved, but that does not work here. Its status is
 * ERROR, and it can only be removed. The settings are ignored, except for detached.
 *
 * rootfs is the root directory of the container, or NULL, and context_workdir is the directory of its context. The
 * volumes of the mounts are created there.
 *
 * directory is where the container is saved, or NULL if it is not. Then it is remembered there if the container has to
 * start after a reset. The string must stay valid until the container is destroyed.
 *
 * shared_heap is the memory with shared_heap_size bytes for the ocre:shared_heap capability. NULL if the container does
 * not have it.
 */
struct ocre_container *ocre_container_create(const char *img_path, const char *rootfs, const char *context_workdir,
					     const char *directory, void *shared_heap, size_t shared_heap_size,
					     const char *container_id, const struct ocre_container_config *config,
					     const int stdio[3], bool saved, bool usable, struct ocre_error *error);
int ocre_container_destroy(struct ocre_container *container, struct ocre_error *error);

/* The container is removed from the context when it exits or if it fails to start. Its own thread does this, or
 * ocre_container_start() if it could not be started.
 */
void ocre_container_set_auto_remove(struct ocre_container *container, struct ocre_context *context);

/* What ocre_container_stop() and ocre_container_kill() do. Without by_user, this is not what the user wants, for
 * example because the application ends. So it does not change if the container starts after a reset.
 */
int ocre_container_end(struct ocre_container *container, bool kill, bool by_user, struct ocre_error *error);

/* The structure is only freed after one more ocre_container_release() */
void ocre_container_hold(struct ocre_container *container);

#endif /* CONTAINER_H */
