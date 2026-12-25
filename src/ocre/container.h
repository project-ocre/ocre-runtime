/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>

#include <ocre/ocre.h>

struct ocre_container;

/* workdir is the root directory of the container, or NULL, and context_workdir is the directory of its context.
 *
 * volumes_dir is the directory of the named volumes. It is only needed if there are any in the mounts.
 *
 * shared_heap is the memory with shared_heap_size bytes for the ocre:shared_heap capability. NULL if the container does
 * not have it.
 */
struct ocre_container *ocre_container_create(const char *img_path, const char *workdir, const char *context_workdir,
					     const char *volumes_dir, void *shared_heap, size_t shared_heap_size,
					     const char *runtime, const char *container_id, bool detached,
					     const struct ocre_container_args *arguments, int stdin_fd, int stdout_fd,
					     int stderr_fd);
int ocre_container_destroy(struct ocre_container *container);

/* The container is removed from the context when it exits or if it fails to start. ocre_container_start() does this, or
 * the container itself if it is detached.
 */
void ocre_container_set_auto_remove(struct ocre_container *container, struct ocre_context *context);

/* The structure is only freed after one more ocre_container_release() */
void ocre_container_hold(struct ocre_container *container);
