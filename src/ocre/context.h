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
struct ocre_container_additions;
struct ocre_container_config;
struct ocre_error;

struct ocre_oci_load;

/**
 * @file
 * @brief What only the library itself and the programs of Ocre do with a context
 *
 * The context is what is in the working directory: the images, and the containers. The structure is only how a process
 * accesses it.
 *
 * The functions here do not empty the structure for the error. Check ocre_error_set().
 */

/**
 * @brief Create a context for a working directory that already exists
 *
 * Unlike ocre_create_context(), this does not lock the directory, and does not create anything there. Check
 * ocre_populate_context_workdir().
 *
 * @param workdir The working directory. The string is copied.
 * @param shared_heap The memory for the ocre:shared_heap capability. The context does not free it. If it is NULL, the
 * context allocates it when a container needs it.
 * @param shared_heap_size Its size in bytes. Not used if shared_heap is NULL.
 * @param keep_containers If it is true, and also CONFIG_OCRE_KEEP_CONTAINERS is set, this loads the containers that are
 * in the working directory, and saves the new ones there. Otherwise, only the caller knows about them.
 * @param error Why it failed. Can be NULL.
 *
 * @return The context, or NULL on failure. It has to be released with ocre_context_destroy() or ocre_context_close().
 */
struct ocre_context *ocre_context_create(const char *workdir, void *shared_heap, size_t shared_heap_size,
					 bool keep_containers, struct ocre_error *error);

/**
 * @brief Kill all the containers, remove the ones that are not kept, and close the context
 *
 * If a container does not end, this fails after some time, and the context can still be used.
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_destroy(struct ocre_context *context);

/**
 * @brief Free the structure, and the ones of the containers
 *
 * Everything stays in the working directory, so the containers can be loaded again. None of them can be running.
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_close(struct ocre_context *context);

/**
 * @brief Load a container that is already in the working directory
 *
 * This is like ocre_context_create_container(), but the container is already in the context: it has a directory, which
 * is not changed, except for the root filesystem if it is missing. ocre_context_remove_container() removes it from the
 * context, with its directory.
 *
 * The caller has to do what these settings say: auto_remove, interactive and restart. They are ignored here. So the
 * container is not removed when it exits, even if this is in the settings.
 *
 * @param context The context
 * @param container_id The ID, which is also the name of the directory. It must not be NULL.
 * @param config The settings. They are only needed until this returns.
 * @param stdin_fd File descriptor for the standard input. The default one if it is 0 or negative, as for the next two.
 * @param stdout_fd File descriptor for the standard output
 * @param stderr_fd File descriptor for the standard error
 * @param[out] additions For a container that is new, and was not saved yet: what its image has added. It should be
 * cleared with ocre_container_additions_clear(), even on failure. NULL for one that was saved.
 * @param error Why it failed. Can be NULL.
 *
 * @return The container, which belongs to the context, or NULL on failure
 */
struct ocre_container *ocre_context_load_container(struct ocre_context *context, const char *container_id,
						   const struct ocre_container_config *config, int stdin_fd,
						   int stdout_fd, int stderr_fd,
						   struct ocre_container_additions *additions,
						   struct ocre_error *error);

/**
 * @brief Store the images of a file that was read completely
 *
 * This is the last part of ocre_context_load_image(). Nobody else changes the images at the same time.
 *
 * @param context The context
 * @param load From ocre_image_load(). The caller still has to destroy it.
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_store_images(struct ocre_context *context, struct ocre_oci_load *load, struct ocre_error *error);

/**
 * @brief Free the stacks of the containers that have ended, also of the last one that has removed itself
 *
 * Every function of the context does it for the one that has removed itself.
 */
void ocre_context_join_ended_threads(struct ocre_context *context);

/**
 * @brief Remove a container with automatic removal, after it has ended
 *
 * Called by the thread of this container. The thread must end soon after this, and must not lock the context again.
 */
void ocre_context_container_ended(struct ocre_context *context, struct ocre_container *container);

#endif /* CONTEXT_H */
