/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_RUNTIME_VTABLE_H
#define OCRE_RUNTIME_VTABLE_H

#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#include <semaphore.h>

#include <ocre/error.h>

struct ocre_vfs;
struct ocre_vfs_image;

/**
 * @brief What a runtime engine needs to create an instance
 * @headerfile vtable.h <ocre/runtime/vtable.h>
 *
 * Ocre sets all the members. Who calls the runtime engine without Ocre, for example another runtime engine, only needs
 * the place of the program, which are the members that begin with img_: zero is a good default for all the others. A
 * later version of Ocre can have more members, and zero then means the same as before.
 */
struct ocre_runtime_create_args {
	/** @brief Name of the container
	 *
	 * It is only valid until create() returns.
	 */
	const char *container_id;

	/** @brief Path of the file with the program, which is a layer of the image
	 *
	 * It is relative if the working directory of the context is relative, as the default one on Linux is. It is
	 * only valid until create() returns.
	 */
	const char *img_path;

	/** @brief Where the program begins in this file, in bytes */
	uint64_t img_offset;

	/** @brief Size of the program in bytes. 0 is everything after the offset. */
	size_t img_size;

	/** @brief Name of the image, for messages. NULL if it has none. It is only valid until create() returns. */
	const char *image;

	/** @brief The name of the program, which the container gets as argv[0]
	 *
	 * NULL if it is not known. Then it is a good idea to use img_path. It is valid until the instance is destroyed.
	 */
	const char *program;

	/** @brief Working directory of the context that the instance belongs to
	 *
	 * It can be relative. It is different for each context, and the same for all its containers, also if they run
	 * in different processes. It is only for what connects the containers of a context, such as some drivers of
	 * virtual files. With NULL, these do not work. A runtime engine without this ignores it. The container must not
	 * get access to this directory. The string is only valid until create() returns.
	 */
	const char *context_workdir;

	/** @brief A NULL-terminated array of capabilities for the runtime instance
	 *
	 * NULL if there are none. It is only valid until create() returns.
	 */
	const char **capabilities;

	/** @brief A NULL-terminated array of command line arguments to be passed to the container
	 *
	 * NULL if there are none. It is valid until the instance is destroyed.
	 */
	const char **argv;

	/** @brief A NULL-terminated array of environment variables to be passed to the container
	 *
	 * NULL if there are none. It is valid until the instance is destroyed.
	 */
	const char **envp;

	/** @brief A NULL-terminated array of the files and directories for the runtime instance
	 *
	 * They are in the form "PATH=DRIVER[,OPTION[=VALUE]]...". NULL if there are none. The mounts, and the root
	 * directory for the filesystem capability, are here too, as "PATH=bind,src=SOURCE[,ro]". Each path is absolute,
	 * only there once, and does not have ".", ".." or repeated '/'. If the runtime engine does not support one of
	 * them, it must fail instead of ignoring it. The array is only valid until create() returns.
	 */
	const char **devices;

	/** @brief The files of the image, for the devices "PATH=image,src=PATH_IN_THE_IMAGE"
	 *
	 * Only for a runtime engine that uses the drivers of Ocre, which no other one can do now. NULL if there is no
	 * such device. It is valid until the instance is destroyed.
	 */
	const struct ocre_vfs_image *image_files;

	/** @brief Compare the virtual files with what the image needs
	 *
	 * Only for a runtime engine that uses the drivers of Ocre, which no other one can do now. It has to call this
	 * after they were mounted. If it returns negative, the reason is already in the error, and create() must fail.
	 * NULL if there is nothing to compare. It is only valid until create() returns.
	 */
	int (*check_files)(void *arg, struct ocre_vfs *vfs);

	/** @brief For check_files() */
	void *check_files_arg;

	/** @brief Memory that the containers with the ocre:shared_heap capability in the same context have in common
	 *
	 * It is valid until the instance is destroyed. NULL if the instance does not have this capability.
	 */
	void *shared_heap;

	/** @brief Size of shared_heap in bytes, or 0 if it is NULL */
	size_t shared_heap_size;

	/** @brief File descriptor for the standard output. It should be valid and open. 0 for the one of this program.
	 */
	int stdout_fd;

	/** @brief File descriptor for the standard error. It should be valid and open. 0 for the one of this program.
	 */
	int stderr_fd;

	/** @brief Why create() has failed, for the user
	 *
	 * Set it with ocre_error_set() before create() returns NULL. It is empty at the beginning. Otherwise, the user
	 * is only told that this runtime engine has failed. NULL if nobody wants to know it, which ocre_error_set()
	 * accepts. It is only valid until create() returns.
	 */
	struct ocre_error *error;
};

/**
 * @brief Runtime Engine Virtual Table
 * @headerfile vtable.h <ocre/runtime/vtable.h>
 *
 * This is the interface between the ocre container and the runtime engine.
 *
 * The functions create(), destroy(), thread_execute() and kill() are required, and so is unpause() if there is a
 * pause(). Ocre does not check if they are there. The others can be NULL. Without stop() or pause(), the function of
 * the API with this name fails.
 *
 * docs/building/application/CustomRuntime.md has the order in which Ocre calls them, and a small example. The built-in
 * runtime engine, in src/runtime/wamr-wasip1/wamr.c, is a complete one.
 */
struct ocre_runtime_vtable {
	/**
	 * @brief Runtime Engine Name
	 *
	 * This is the name of the runtime engine. Should be a zero-terminated string.
	 *
	 * It should be unique among all registered runtime engines. Please refer to
	 * docs/building/application/CustomRuntime.md for the list of assigned runtime engine names.
	 */
	const char *const runtime_name;

	/**
	 * @brief The platforms of the images that it runs, such as wasip1/wasm
	 *
	 * The best one first, and NULL at the end. Ocre uses the first runtime engine that has the platform of an
	 * image. If this is NULL, it never chooses this one by itself, and the image or the user has to give its name.
	 * Please refer to docs/containers/ImageFormat.md for the names.
	 */
	const char *const *platforms;

	/**
	 * @brief The format of the compiled programs (AOT) that it runs, such as wamr-6
	 *
	 * It has to be the same as in the label org.project-ocre.aot of the image. NULL if it runs none.
	 */
	const char *aot;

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
	 * @param args What the instance needs. The structure is only valid until this function returns. If it fails,
	 * set the reason in its member error.
	 *
	 * @return Pointer to the runtime context on success, NULL on failure
	 */
	void *(*create)(const struct ocre_runtime_create_args *args);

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
	 * @param stdin_fd File descriptor for the standard input of this execution. It is valid and open until this
	 * function returns. The next time, it can be another one.
	 * @param sem Pointer to the semaphore to post to when the instance is ready to be killed. Post it exactly once
	 * each time, also after an error: ocre_container_start() waits for it.
	 *
	 * @return exit status of the container
	 */

	int (*thread_execute)(void *runtime_context, int stdin_fd, sem_t *sem);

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
