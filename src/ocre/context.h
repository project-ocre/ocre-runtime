/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTEXT_H
#define CONTEXT_H

#include <stdbool.h>
#include <stddef.h>

struct ocre_context;
struct ocre_container;
struct ocre_container_config;
struct ocre_error;

/*
 * The context is what is in the working directory: the images, and the containers. The structure is only how a process
 * accesses it.
 *
 * The functions here do not empty the structure for the error. Check ocre_error_set().
 */

/* shared_heap is the memory for the ocre:shared_heap capability, with shared_heap_size bytes. The
 * context does not free it. If it is NULL, the context allocates it when a container needs it.
 *
 * If keep_containers is true, and also CONFIG_OCRE_KEEP_CONTAINERS is set, this loads the containers that are in the
 * working directory, and saves the new ones there. Otherwise, only the caller knows about them.
 */
struct ocre_context *ocre_context_create(const char *workdir, void *shared_heap, size_t shared_heap_size,
					 bool keep_containers, struct ocre_error *error);

/* Kills all the containers, removes the ones that are not kept, and closes the context. If a container does not end,
 * this fails after some time, and the context can still be used.
 */
int ocre_context_destroy(struct ocre_context *context);

/* Frees the structure, and the ones of the containers. Everything stays in the working directory, so the containers can
 * be loaded again. None of them can be running.
 */
int ocre_context_close(struct ocre_context *context);

/* Like ocre_context_create_container(), but the container is already in the context: it has a directory, which is not
 * changed, except for the root filesystem if it is missing. ocre_context_remove_container() removes it from the
 * context, with its directory. This does not remove it when it exits, even if this is in the settings.
 *
 * saved is false for a container that is new, and was not saved yet.
 */
struct ocre_container *ocre_context_load_container(struct ocre_context *context, const char *container_id,
						   const struct ocre_container_config *config, bool saved, int stdin_fd,
						   int stdout_fd, int stderr_fd, struct ocre_error *error);

/* Called by the thread of a container with automatic removal, after the container has ended. It removes the container.
 * The thread must end soon after this, and must not lock the context again.
 */
void ocre_context_container_ended(struct ocre_context *context, struct ocre_container *container);

#endif /* CONTEXT_H */
