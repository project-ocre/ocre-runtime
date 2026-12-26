/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_RUNTIME_VTABLE_H
#define OCRE_RUNTIME_VTABLE_H

#include <stddef.h>
#include <pthread.h>
#include <semaphore.h>

/**
 * @brief Runtime Engine Virtual Table
 * @headerfile vtable.h <ocre/runtime/vtable.h>
 *
 * This is the interface between the ocre container and the runtime engine.
 *
 * These functions are guaranteed to be operated according to the Ocre Container lifecycle
 * specification.
 *
 * Please refer to docs/CustomRuntime.md for more details, and for a small example.
 *
 * Refer to the wamr engine implementation for an example of how to implement this interface.
 */
struct ocre_runtime_vtable {
	/**
	 * @brief Runtime Engine Name
	 *
	 * This is the name of the runtime engine. Should be a zero-terminated string.
	 *
	 * It should be unique among all registered runtime engines. Please refer to
	 * docs/CustomRuntime.md for the list of assigned runtime engine names.
	 */
	const char *const runtime_name;

	/**
	 * @brief Initialize the runtime engine
	 *
	 * This function is called when the runtime engine is initialized. It is called only once on
	 * start and before any other functions are called.
	 *
	 * @return 0 on success, non-zero on failure
	 */
	int (*init)(void);

	/**
	 * @brief Deinitialize the runtime engine
	 *
	 * This function is called when the runtime engine is deinitialized.
	 *
	 * @return 0 on success, non-zero on failure
	 */
	int (*deinit)(void);

	/**
	 * @brief Create a new runtime instance
	 *
	 * This function is called when a new runtime instance is created.
	 *
	 * This function will return an opaque pointer to the context of the runtime instance. It
	 * can be anything managed internally by the runtime engine. It cannot be NULL, as it will indicate
	 * error. This value is passed as a parameter to the other functions in this interface.
	 *
	 * @param container_id Name of the container. Never NULL. It is only valid until this function returns.
	 * @param img_path Path to the image file. It is relative if the working directory of the context is relative,
	 * as the default one on Linux is.
	 * @param context_workdir Working directory of the context that the instance belongs to. Never NULL, but it can
	 * be relative. It is different for each context, and the same for all its containers, also if they run in
	 * different processes. It is only for what connects the containers of a context, such as some drivers of
	 * virtual files. A runtime engine without this ignores it. The container must not get access to this
	 * directory. The string is only valid until this function returns.
	 * @param capabilities A NULL-terminated array of capabilities for the runtime instance
	 * @param argv A NULL-terminated array of command line arguments to be passed to the
	 * container
	 * @param envp A NULL-terminated array of environment variables to be passed to the
	 * container
	 * @param devices A NULL-terminated array of the files and directories for the runtime instance, in the form
	 * "PATH=DRIVER[,OPTION[=VALUE]]...". Can be NULL. The mounts, and the root directory for the filesystem
	 * capability, are here too, as "PATH=bind,src=SOURCE[,ro]". Each path is absolute, only there once, and does
	 * not have ".", ".." or repeated '/'. If the runtime engine does not support one of them, it must fail instead
	 * of ignoring it.
	 * @param shared_heap Memory that the containers with the ocre:shared_heap capability in the same context have
	 * in common. It is valid until the instance is destroyed. NULL if the instance does not have this capability.
	 * @param shared_heap_size Size of shared_heap in bytes, or 0 if it is NULL
	 * @param stdin_fd The file descriptor to use for stdin. Should be valid and open
	 * @param stdout_fd The file descriptor to use for stdout. Should be valid and open
	 * @param stderr_fd The file descriptor to use for stderr. Should be valid and open
	 *
	 * @return Pointer to the runtime context on success, NULL on failure
	 */
	void *(*create)(const char *container_id, const char *img_path, const char *context_workdir,
			const char **capabilities, const char **argv, const char **envp, const char **devices,
			void *shared_heap, size_t shared_heap_size, int stdin_fd, int stdout_fd, int stderr_fd);

	/**
	 * @brief Destroy a runtime instance
	 *
	 * This function is called when a runtime instance is destroyed. This is guaranteed to be
	 * called only when the container should not be running or paused.
	 *
	 * @param runtime_context Pointer to the runtime context
	 * @return 0 on success, non-zero on failure
	 */
	int (*destroy)(void *runtime_context);

	/**
	 * @brief Thread execute function for the runtime engine.
	 *
	 * This function is called inside a thread when the container is started. It should execute
	 * the container's main function, block and eventually return the exit status. After this, it can
	 * be called again for the same instance: in a new thread, or in the same one if the container
	 * starts again because of its restart policy.
	 *
	 * The exit status must be made with OCRE_W_EXITCODE() of ocre/container.h, for example
	 * OCRE_W_EXITCODE(exit_code, 0) if the container ended by itself, or
	 * OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL) if it was killed.
	 *
	 * @param runtime_context Pointer to the runtime context returned by create
	 * @param sem Pointer to the semaphore to post to when the instance is ready to
	 * be killed
	 *
	 * @return exit status of the container
	 */

	int (*thread_execute)(void *runtime_context, sem_t *sem);

	/**
	 * @brief Stop a runtime instance
	 *
	 * This function is called when a runtime instance is requested to stop. It is called after the semaphore of
	 * thread_execute() was posted, while Ocre sees the container as running or paused. The container can also
	 * have just ended: thread_execute() has returned, but Ocre does not know it yet. Then do nothing, and return
	 * an error. If it is paused, unpause is called after this function.
	 *
	 * @param runtime_context Pointer to the runtime context
	 * @return 0 on success, non-zero on failure
	 */
	int (*stop)(void *runtime_context);

	/**
	 * @brief Kill a runtime instance
	 *
	 * This function is called when a runtime instance is requested to be killed. It is called after the semaphore
	 * of thread_execute() was posted, while Ocre sees the container as running or paused. The container can also
	 * have just ended: thread_execute() has returned, but Ocre does not know it yet. Then do nothing, and return
	 * an error. This should terminate the container immediately. If it is paused, unpause is called after this
	 * function.
	 *
	 * @param runtime_context Pointer to the runtime context
	 * @return 0 on success, non-zero on failure
	 */
	int (*kill)(void *runtime_context);

	/**
	 * @brief Pause a runtime instance
	 *
	 * This function is called when a runtime instance is requested to be paused. It is called after the semaphore
	 * of thread_execute() was posted, while Ocre sees the container as running. The container can also have just
	 * ended: thread_execute() has returned, but Ocre does not know it yet. Then do nothing, and return an error.
	 *
	 * @param runtime_context Pointer to the runtime context
	 * @return 0 on success, non-zero on failure
	 */
	int (*pause)(void *runtime_context);

	/**
	 * @brief Unpause a runtime instance
	 *
	 * This function is called when a runtime instance is requested to be unpaused. This is
	 * guaranteed to be called only when the container is paused. If the container has just ended,
	 * for example because it was killed, this must not fail.
	 *
	 * @param runtime_context Pointer to the runtime context
	 * @return 0 on success, non-zero on failure
	 */
	int (*unpause)(void *runtime_context);
};

#endif /* OCRE_RUNTIME_VTABLE_H */
