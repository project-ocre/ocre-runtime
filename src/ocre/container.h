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

/**
 * @file
 * @brief What only the context and the library itself do with a container
 *
 * The functions here do not empty the structure for the error. Check ocre_error_set().
 */

/** What a new container has, because its image needs it */
struct ocre_container_additions {
	char **devices;	 /**< To be saved with the ones of the user, ending with NULL. NULL if there are none. */
	char **warnings; /**< For the user, ending with NULL. NULL if there are none. */
};

/** @brief Free the memory, and set everything to zero */
void ocre_container_additions_clear(struct ocre_container_additions *additions);

/**
 * @brief Create a container, which is not in the list of a context yet
 *
 * @param rootfs The root directory of the container, or NULL. The directory `volumes` next to it gets the container's
 * own copies of some volumes of the image.
 * @param context_workdir The directory of its context. The volumes of the mounts are created there.
 * @param directory Where the container is saved. It is also remembered there if the container has to start after a
 * reset. NULL if it is not saved. The string must stay valid until the container is destroyed.
 * @param shared_heap The memory for the ocre:shared_heap capability. NULL if the container does not have it.
 * @param shared_heap_size Its size in bytes
 * @param container_id The ID. Unlike in ocre_context_create_container(), it must not be NULL.
 * @param config The settings, as chosen when the container was created. They are only needed until this returns. The
 * auto_remove is for the context, which has also checked the restart policy.
 * @param stdio The file descriptors for the standard input, output and error. Each one is the default if it is 0 or
 * negative.
 * @param saved True for a container that existed before. Then the sources of its mounts do not have to exist yet.
 * @param usable If it is false, this is only the place of a container that was saved, but that does not work here. Its
 * status is OCRE_CONTAINER_STATUS_ERROR, and it can only be removed. The settings are ignored, except for detached and
 * the name of the image.
 * @param[out] additions What the image has added. It should be cleared with ocre_container_additions_clear(), even on
 * failure. NULL if the container is not new.
 * @param error Why it failed. Can be NULL.
 *
 * @return The container, or NULL on failure. It has to be released with ocre_container_destroy().
 */
struct ocre_container *ocre_container_create(const char *rootfs, const char *context_workdir, const char *directory,
					     void *shared_heap, size_t shared_heap_size, const char *container_id,
					     const struct ocre_container_config *config, const int stdio[3], bool saved,
					     bool usable, struct ocre_container_additions *additions,
					     struct ocre_error *error);

/**
 * @brief Destroy a container that is not running or paused
 *
 * If it is about to start again because of its restart policy, it does not. Its directory and the list of the context
 * are not changed.
 *
 * Who still holds the container only sees that its status is OCRE_CONTAINER_STATUS_UNKNOWN. The structure is freed when
 * nobody holds it anymore.
 *
 * @param container The container. NULL is an error.
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, -1 on failure
 */
int ocre_container_destroy(struct ocre_container *container, struct ocre_error *error);

/**
 * @brief Tell a container to which context it belongs
 *
 * With auto_remove, the container is removed from the context when it exits or if it fails to start. Its own thread
 * does this, or ocre_container_start() if it could not be started.
 *
 * To be called before anybody else can use the container.
 */
void ocre_container_set_context(struct ocre_container *container, struct ocre_context *context, bool auto_remove);

/**
 * @brief Free the stack of a container that has ended
 *
 * ocre_container_get_status() and the functions that wait for the container do this too. This one never waits: it does
 * nothing if somebody else uses the container at the moment.
 */
void ocre_container_join_ended_thread(struct ocre_container *container);

/**
 * @brief What ocre_container_stop() and ocre_container_kill() do
 *
 * If the container is about to start again because of its restart policy, it does not, and this is a success.
 *
 * @param container The container. NULL is an error.
 * @param kill True to kill it, and false to ask it to stop
 * @param by_user False if this is not what the user wants, for example because the application ends. So it does not
 * change if the container starts after a reset.
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_container_end(struct ocre_container *container, bool kill, bool by_user, struct ocre_error *error);

/** @brief Get the name of the runtime engine of a container. NULL if the container cannot be used. */
const char *ocre_container_get_runtime(const struct ocre_container *container);

/**
 * @brief Keep the structure of a container, also if the container is removed
 *
 * The structure is only freed after one more ocre_container_release(). Only call this if the container cannot be
 * removed at the same time, for example while the context is locked. The others use ocre_context_hold_container().
 */
void ocre_container_hold(struct ocre_container *container);

/** The files of a client, for one run of a container */
struct ocre_container_files {
	/**
	 * The file descriptors for the standard input, output and error, or negative for the ones that do not change.
	 * They have priority over what the container uses otherwise, and what it writes to them is not in the log. The
	 * container has its own copies, so the caller can close them, and still has to do this. NULL for none.
	 *
	 * The ones for the output have no effect if the container was created with its own standard output or error,
	 * because then the runtime engine writes to these files itself. The same if CONFIG_OCRE_CONTAINER_LOG_SIZE is
	 * 0: then all the containers write directly to the output of this program.
	 */
	const int *own;

	/** As the arguments of ocre_container_set_foreground(), or NULL */
	const int *foreground;

	/**
	 * As the argument of ocre_container_set_input(), or NULL. After this run, the container has no input. If this
	 * is not possible, the container keeps the one that it has.
	 */
	const int *input;

	/** Called when it is certain that this run belongs to the caller, before the container runs. Can be NULL. */
	void (*reserved)(void *arg);
	void *arg; /**< For reserved() */

	/** After a restart of the device: only start it if the user has neither started nor stopped it since then */
	bool at_boot;
};

/**
 * @brief Start a container with the files of a client
 *
 * This is ocre_container_start_and_wait() for a client that has chosen the files of a container that already exists, as
 * in struct ocre_container_args. If the container starts again because of its restart policy, it does not have them
 * anymore. If two clients start it at the same time, one fails, and the container has the files of the other one.
 *
 * @param container The container
 * @param files The files. NULL for none.
 * @param status As in ocre_container_start_and_wait()
 * @param cancel_fd The same
 * @param error Why it failed. Can be NULL. On Zephyr it always fails with files->own, because it cannot copy a file
 * descriptor.
 *
 * @return As ocre_container_start_and_wait()
 */
int ocre_container_start_with_files(struct ocre_container *container, const struct ocre_container_files *files,
				    int *status, int cancel_fd, struct ocre_error *error);

#endif /* CONTAINER_H */
