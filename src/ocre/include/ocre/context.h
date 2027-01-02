/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_CONTEXT_H
#define OCRE_CONTEXT_H

#include <stdbool.h>
#include <stdint.h>

#include <ocre/container.h>
#include <ocre/error.h>

/**
 * @class ocre_context
 * @headerfile ocre.h <ocre/ocre.h>
 * @brief Ocre Context
 *
 * The context is created by ocre_create_context() and destroyed by ocre_destroy_context(). It is used to interact with
 * Ocre Library and passed around as pointers.
 *
 * The Ocre Context is a manager for a set of containers on their own runtime engines.
 */
struct ocre_context;

/**
 * @brief Container arguments
 * @headerfile ocre.h <ocre/ocre.h>
 *
 * The settings of a container that are optional. For all of them, zero is the default, which is NULL for a pointer. So
 * only set the ones that you need, in a structure where everything else is zero:
 *
 * @code
 * const struct ocre_container_args arguments = {.argv = argv, .auto_remove = true};
 * @endcode
 *
 * Ocre copies what it needs, so all of this can be freed after ocre_context_create_container() returns.
 */
struct ocre_container_args {
	/** @brief name of the runtime engine
	 *
	 * With NULL, it is the one that the image asks for, or else the first one that runs the platform of the image,
	 * in the order in which they were registered. The built-in one, "wamr/wasip1", is always the first.
	 */
	const char *runtime;

	/** @brief another program of the image
	 *
	 * The path of a file in the image, such as "/other.wasm". It replaces ENTRYPOINT, and then CMD of the image is
	 * not used either. With an empty text, there is no ENTRYPOINT, and argv[0] is the program. With NULL, it is the
	 * ENTRYPOINT of the image. If the image has only CMD, argv replaces all of it, so argv[0] is the program then
	 * too.
	 */
	const char *entrypoint;

	/** @brief arguments to the container
	 *
	 * It is passed as parameters to the container's entry point. This is a NULL-terminated array of pointers to
	 * standard (zero-terminated) character C strings.
	 *
	 * Should not include the container's name. Any value here, starting from argv[0] will be passed to the
	 * container's entry point as argv[1] and so on. Without an entry point, argv[0] is the program: check
	 * entrypoint. With NULL, the container gets CMD of the image.
	 *
	 * Example:
	 * @code
	 * const char *argv[] = {
	 *     "arg1",
	 *     "arg2",
	 *     NULL
	 * };
	 * @endcode
	 */
	const char **argv;

	/** @brief environment variables to the container
	 *
	 * It is passed as environment variables to the container's entry point.
	 *
	 * The values should be in the format "VAR=value". With only "VAR", the container does not have this variable,
	 * even if its image sets it.
	 *
	 * Example:
	 * @code
	 * const char *envp[] = {
	 *     "VAR1=value1",
	 *     "VAR2=value2",
	 *     NULL
	 * };
	 * @endcode
	 */
	const char **envp;

	/** @brief enabled permissions and features for the container
	 *
	 * It is used to enable specific container features and permissions. The possible values depends on the
	 * implementation. Check the full documentation for more details.
	 *
	 * This is a NULL-terminated array of pointers to standard (zero-terminated) character C strings.
	 *
	 * Example:
	 * @code
	 * const char *capabilities[] = {
	 *     "filesystem",
	 *     "networking",
	 *     "ocre:shared_heap",
	 *     NULL
	 * };
	 * @endcode
	 */
	const char **capabilities;

	/** @brief Virtual mounts for the container.
	 *
	 * It is used to expose files and directories. This is a NULL-terminated array of pointers to standard
	 * (zero-terminated) character C strings and is in the form "<source>:<destination>[:ro]". With ":ro", the
	 * container cannot change them.
	 *
	 * The current implementation supports the following:
	 * - "/absolute/path/on/host:/absolute/path/in/container" to mount a directory or a file from the host into the
	 * container, or a character device of Linux or NuttX. It must exist.
	 * - "name:/absolute/path/in/container" to mount a volume. This is a directory managed by Ocre, in the "volumes"
	 * subdirectory of the working directory. It is created if it does not exist, and it is not removed with the
	 * container. The names follow the same rules as the names of the containers.
	 *
	 * They are short forms of the driver "bind" in the devices: "/data=bind,src=/source,ro". Each path in the
	 * container can only be used once, in all the mounts and devices.
	 *
	 * On NuttX and Zephyr, files and ":ro" need CONFIG_OCRE_VFS_BIND. Without it, the container is not created.
	 *
	 * The Ocre Process should have the necessary permissions to access the source.
	 *
	 * Example:
	 * @code
	 * const char *mounts[] = {
	 *     "/dev:/dev",
	 *     "my-data:/data",
	 *     "/etc/app.conf:/etc/app.conf:ro",
	 *     NULL
	 * };
	 * @endcode
	 */
	const char **mounts;

	/** @brief Virtual files for the container
	 *
	 * Files that are served by drivers of Ocre. The container uses them like any other file. If there is a file
	 * with the same path in the container, the virtual file hides it. Check docs/using/vfs/README.md for the
	 * drivers.
	 *
	 * This is a NULL-terminated array of pointers to standard (zero-terminated) character C strings and is in the
	 * form "PATH=DRIVER[,OPTION[=VALUE]]...". To use one of the characters '=', ',' or '\' in a path, name or
	 * value, write a '\' before it.
	 *
	 * On NuttX and Zephyr, this needs CONFIG_OCRE_VFS. Without it, the container is not created. Only directories
	 * with the driver "bind", and without its option "ro", always work.
	 *
	 * Example:
	 * @code
	 * const char *devices[] = {
	 *     "/dev/null=null",
	 *     "/dev/tick=timer,every=1000",
	 *     NULL
	 * };
	 * @endcode
	 */
	const char **devices;

	/** @brief Names of the needs of the image that are switched off
	 *
	 * An image can say what it needs, for example a virtual file. If something is missing, the container is not
	 * created. For the needs in this NULL-terminated array, Ocre does not check it, and mounts nothing by itself.
	 * With "all", these are all of them. A name that the image does not have is an error.
	 *
	 * Example:
	 * @code
	 * const char *no_needs[] = {
	 *     "led",
	 *     NULL
	 * };
	 * @endcode
	 */
	const char **no_needs;

	/** @brief Called for each warning about the image, before ocre_context_create_container() returns
	 *
	 * For example, if the image can use something else that was not given. It is only called if the container was
	 * created, and it must not use the context. The text is one line, without "Warning:" at the beginning, and
	 * only valid during the call. With NULL, nobody gets the warnings.
	 */
	void (*warning)(void *arg, const char *text);

	/** @brief The first argument of warning() */
	void *warning_arg;

	/** @brief When to start the container again after it exits
	 *
	 * NULL is the same as "no". The others are "on-failure", "on-failure:MAX_RETRIES", "always" and
	 * "unless-stopped". They need a detached container, and cannot be used together with auto_remove. Otherwise,
	 * or if the policy is not valid, the container is not created.
	 *
	 * Between two runs, the container is EXITED. It does not start again after ocre_container_stop() or
	 * ocre_container_kill(), which can also be used then, until ocre_container_start().
	 *
	 * After a restart of the system, "always" and "unless-stopped" are different. Check
	 * ocre_context_start_at_boot(). If the containers are not kept, they do the same.
	 */
	const char *restart;

	/** @brief Remove the container when it exits, or if it fails to start
	 *
	 * It cannot be used together with a restart policy: then the container is not created. With this, the pointer
	 * to the container is not valid anymore after ocre_container_start() returns. To use it after that, call
	 * ocre_context_hold_container() before starting the container.
	 */
	bool auto_remove;

	/** @brief Keep the input of a detached container open, for ocre_container_attach()
	 *
	 * Otherwise, the input of a detached container is always at its end. If it is not detached, this is ignored.
	 */
	bool interactive;

	/** @brief File descriptor that the container uses as its standard input
	 *
	 * With 0, or a negative number, it is the default one: the standard input of this process, but only if the
	 * container is not detached. A detached container never reads it. If it is interactive, it gets what is typed
	 * in ocre_container_attach(). If not, its input is always at the end. To give it the standard input of this
	 * process anyway, duplicate it with dup().
	 *
	 * The file descriptors must stay open for as long as the container can use them. Ocre does not close them.
	 */
	int stdin_fd;

	/** @brief File descriptor that the container uses as its standard output
	 *
	 * With 0, or a negative number, it is the default one: the standard output of this process, and the log if
	 * there is one. If the container is detached and there is a log, it is only the log.
	 */
	int stdout_fd;

	/** @brief File descriptor that the container uses as its standard error
	 *
	 * The same as stdout_fd, but the default is the standard error.
	 */
	int stderr_fd;
};

/**
 * @brief An image in the local storage
 * @headerfile ocre.h <ocre/ocre.h>
 */
struct ocre_image {
	const char *name;     /**< @brief Name of the image, with the tag. NULL if it has lost its name. */
	const char *digest;   /**< @brief Digest, as "sha256:" and 64 hexadecimal digits. NULL for a file from before
			       * version 0.9.0, which is not an image anymore. It can only be removed.
			       */
	const char *platform; /**< @brief The platform of its program, such as "wasip1/wasm". Can be NULL. */
	uint64_t size;	      /**< @brief What its layers need in the storage, in bytes */
	const char *created;  /**< @brief The date in the image, as in "2026-12-20T10:00:00Z". NULL if it has none. */
};

/**
 * @brief How to load images
 * @headerfile ocre.h <ocre/ocre.h>
 *
 * For everything here, zero is the default.
 */
struct ocre_image_options {
	/** @brief The platform of the program to store, such as "wasip1/wasm"
	 *
	 * With NULL, it is the best one that this Ocre can run.
	 */
	const char *platform;

	/** @brief Use http and not https. Only for ocre_context_pull_image() */
	bool plain_http;

	/** @brief Only download the image if a registry can have it. Only for ocre_context_pull_image()
	 *
	 * If the name has no registry, and the user has not chosen a default one or has given this name to an image
	 * here, this does nothing and returns 0. Use it before you create a container.
	 */
	bool if_registry;

	/** @brief Called for each image that is stored
	 *
	 * The name is NULL if the image was asked for by its digest. The digest has "sha256:" at its start. It must not
	 * use the context. To give an image another name, wait until the function returns.
	 */
	void (*loaded)(void *arg, const char *name, const char *digest);

	/** @brief Called if there is something to say to the user
	 *
	 * For example, a registry can tell that an image is old. On NuttX and Zephyr, this also tells if the program
	 * does not fit in the free memory now.
	 */
	void (*warning)(void *arg, const char *text);

	/** @brief Passed to the functions */
	void *arg;
};

/**
 * @brief What ocre_context_get_containers() tells about a container
 * @headerfile ocre.h <ocre/ocre.h>
 */
struct ocre_container_info {
	const char *id;			/**< @brief ID of the container */
	const char *image;		/**< @brief Name of its image */
	ocre_container_status_t status; /**< @brief Its status */
	bool detached;			/**< @brief Whether it is detached */
};

/**
 * @brief Creates a new container within the given context
 * @memberof ocre_context
 *
 * Creates a new container within the given context. The container will be created using the specified image, container
 * ID, and arguments. If the container is detached, it will be run in the background.
 *
 * @param context A pointer to the context in which to create the container
 * @param image The name of the image to use for the container
 * @param container_id The ID to assign to the container. Can be NULL, in which case a random ID will be generated
 * @param detached Whether the container should be detached (run in the background) or not
 * @param arguments Everything else. Can be NULL, and then all of it has the default value
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_EXISTS if there is already a container
 * with this ID, and OCRE_ERROR_NOT_FOUND if there is no such image
 *
 * @return A pointer to the newly created container, or NULL on failure
 */
struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments,
						     struct ocre_error *error);

/**
 * @brief Get a container by its ID
 * @memberof ocre_context
 *
 * @param context A pointer to the context in which to get the container.
 * @param id The ID of the container to get.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is no such container
 *
 * @return A pointer to the container, or NULL if not found. It is valid until the container is removed. Check
 * ocre_context_hold_container() if this can happen at any time.
 */
struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id,
							struct ocre_error *error);

/**
 * @brief Keep the pointer to a container valid
 * @memberof ocre_context
 *
 * A pointer to a container is valid until the container is removed. This is not enough if somebody else can remove it
 * in the meantime: another thread, or the container itself if it was created with auto_remove. For a container that
 * removes itself, call this before ocre_container_start(). For a pointer from another function, such as
 * ocre_context_get_container_by_id(), call this immediately after it. When you do not need the pointer anymore, call
 * ocre_container_release().
 *
 * This does not prevent the container from being removed. If this happens, its ID and its image can still be read, its
 * status is UNKNOWN, and the other functions fail.
 *
 * If the container was removed before this call, a new one could have the same address. If you need a certain
 * container, compare the ID after this.
 *
 * Release all the containers before you call ocre_destroy_context().
 *
 * @param context A pointer to the context of the container
 * @param container A pointer to the container. It can already be invalid.
 *
 * @return 0 on success, non-zero if there is no such container in the context anymore
 */
int ocre_context_hold_container(struct ocre_context *context, struct ocre_container *container);

/**
 * @brief Remove a container
 * @memberof ocre_context
 *
 * @param context A pointer to the context in which to remove the container.
 * @param container A pointer to the container to remove.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_IN_USE if the container is running or
 * paused
 *
 * @return 0 on success, non-zero on failure. This is also a failure if the container was removed, but not all of its
 * files. The error says so, and the pointer is not valid anymore.
 */
int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container,
				  struct ocre_error *error);

/**
 * @brief Start the containers that have to run after a restart of the system
 * @memberof ocre_context
 *
 * This is only for CONFIG_OCRE_KEEP_CONTAINERS. Without this option, it does nothing.
 *
 * With the option, all the containers are kept in the working directory, except for the ones that were created with
 * auto_remove. ocre_create_context() loads them, but does not start them, so all of them are CREATED. Call this once
 * when the application is ready for them, for example after its drivers were initialized and the network is there. It
 * starts these containers, if they have run before:
 * - the ones with the restart policy "always".
 * - the ones with "unless-stopped", except if the last thing that was done with them was ocre_container_stop() or
 * ocre_container_kill().
 *
 * If a container cannot be started, this continues with the next one. A container that was already started is not
 * changed.
 *
 * The clients of the daemon do not have this function. The daemon starts its containers by itself.
 *
 * @param context A pointer to the context with the containers
 *
 * @return 0 on success, non-zero if one of them could not be started
 */
int ocre_context_start_at_boot(struct ocre_context *context);

/**
 * @brief Stop all the containers, because the system or the application ends
 * @memberof ocre_context
 *
 * It asks all the containers to stop, and waits for them. The ones that are still running after the timeout are killed.
 * No container starts again because of its restart policy.
 *
 * A container can also ignore that it was killed, for example an AOT image that only calculates. So this only waits for
 * 5 more seconds after the kill, and then fails. The containers that did not end are still running.
 *
 * This is different from ocre_container_stop() for each container. That one means that the user does not want the
 * container to run anymore. This one means that the containers have to end now, but it does not change what the user
 * wants. So ocre_context_start_at_boot() starts the same ones again the next time.
 *
 * Call this before you reset the device, or before ocre_destroy_context(), which kills the containers without asking
 * them. Do not start containers from other threads in the meantime.
 *
 * The clients of the daemon do not have this function.
 *
 * @param context A pointer to the context with the containers
 * @param timeout_ms How long they can take, in milliseconds. With 0, they are killed immediately.
 *
 * @return 0 if no container is running anymore, non-zero on failure, also if a container did not end
 */
int ocre_context_stop_containers(struct ocre_context *context, int timeout_ms);

/**
 * @brief Remove a volume and all the files in it
 * @memberof ocre_context
 *
 * A volume that is in the mounts of a container is not removed, even if the container is not running, because it could
 * be started again. Remove the container first.
 *
 * @param context A pointer to the context with the volume
 * @param name The name of the volume
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_IN_USE if it returns 1, and
 * OCRE_ERROR_NOT_FOUND if there is no such volume
 *
 * @return 0 on success, 1 if a container uses the volume, negative on failure
 */
int ocre_context_remove_volume(struct ocre_context *context, const char *name, struct ocre_error *error);

/**
 * @brief Load the images of a file to the local storage
 * @memberof ocre_context
 *
 * The file is a tar file with the image layout of OCI. It is only read forward, so it can be a pipe. Nothing is stored
 * before the file is complete. If another image has the name, it loses it.
 *
 * @param context A pointer to the context that will have the images
 * @param fd The file descriptor of the file
 * @param name The name for the image, instead of the one in the file. Only for a file with one image. Can be NULL.
 * @param options Can be NULL
 * @param[out] error Why it failed, or NULL if you do not need it
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_load_image(struct ocre_context *context, int fd, const char *name,
			    const struct ocre_image_options *options, struct ocre_error *error);

/**
 * @brief Download a file with images, and load them as ocre_context_load_image() does
 * @memberof ocre_context
 *
 * It is downloaded by whoever has the working directory. So with a daemon, this is the daemon and not the client.
 *
 * The Ocre Library only has this together with the OcrePull library, which needs libcurl on Linux and
 * CONFIG_OCRE_DOWNLOAD on Zephyr. On NuttX, it is in the library with CONFIG_NETUTILS_WEBCLIENT.
 *
 * @param context A pointer to the context that will have the images
 * @param url Where to download it from, with http or https. On NuttX and Zephyr, https needs
 * CONFIG_OCRE_DOWNLOAD_HTTPS.
 * @param name The name for the image, instead of the one in the file. Can be NULL.
 * @param messages_fd The file descriptor for the progress, if it is a terminal. Only on Linux. Negative for none.
 * @param options Can be NULL
 * @param[out] error Why it failed, or NULL if you do not need it
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_download_image(struct ocre_context *context, const char *url, const char *name, int messages_fd,
				const struct ocre_image_options *options, struct ocre_error *error);

/**
 * @brief Download an image from a registry
 * @memberof ocre_context
 *
 * If the image is already here, this only asks if the name belongs to another one now. Like
 * ocre_context_download_image(), this is only there together with the OcrePull library, and a daemon does it itself.
 *
 * @param context A pointer to the context that will have the image
 * @param name The full name of the image, such as "ghcr.io/user/hello:1.0". Without a registry, it is completed with
 * the default one, if the user has chosen one in the file with the registries
 * @param messages_fd The file descriptor for the progress, if it is a terminal. Only on Linux. Negative for none.
 * @param options Can be NULL
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if the registry does not have
 * it, or does not want to tell
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_pull_image(struct ocre_context *context, const char *name, int messages_fd,
			    const struct ocre_image_options *options, struct ocre_error *error);

/**
 * @brief Save the user and the password for a registry, after asking the registry if they are right
 * @memberof ocre_context
 *
 * They are saved without encryption in the working directory. Only there together with the OcrePull library.
 *
 * In a client of the daemon, this fails if the connection is over a network and has no encryption.
 *
 * @param context A pointer to the context
 * @param registry The registry, as in the name of an image, such as "ghcr.io"
 * @param user The user, or NULL to remove what is saved for this registry
 * @param password The password. A token that can only read is better.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is nothing to remove
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_login(struct ocre_context *context, const char *registry, const char *user, const char *password,
		       struct ocre_error *error);

/**
 * @brief Save images to one file
 * @memberof ocre_context
 *
 * It is a tar file with the image layout of OCI, for ocre_context_load_image() and for other programs. While it is
 * written, no image can be removed.
 *
 * @param context A pointer to the context with the images
 * @param names The names of the images, ending with NULL. An image that is given with its digest has no name in the
 * file.
 * @param fd The file descriptor to write to. It can be a pipe. If nobody reads the pipe anymore, the application gets
 * SIGPIPE, as for each write(). If it ignores this signal, this function fails.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is no such image. In
 * this case, nothing was written.
 *
 * @return 0 on success, negative on failure. Then the file is not complete, and should be removed.
 */
int ocre_context_save_image(struct ocre_context *context, const char *const *names, int fd, struct ocre_error *error);

/**
 * @brief Get what an image says about itself
 * @memberof ocre_context
 *
 * @param context A pointer to the context with the image
 * @param name The name of the image, or its digest
 * @param callback Called for each value, with the name of its field. The fields are the ones of ocre image inspect. A
 * field that is a list comes once for each value. Both texts are only valid until it returns. Must not be NULL, and
 * must not use the context.
 * @param arg Passed to the callback
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is no such image
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_inspect_image(struct ocre_context *context, const char *name,
			       void (*callback)(void *arg, const char *field, const char *value), void *arg,
			       struct ocre_error *error);

/**
 * @brief Give another name to an image
 * @memberof ocre_context
 *
 * If another image has this name, it loses it.
 *
 * @param context A pointer to the context with the image
 * @param name The name of the image, or its digest
 * @param new_name The name that it also gets
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is no such image
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_tag_image(struct ocre_context *context, const char *name, const char *new_name,
			   struct ocre_error *error);

/**
 * @brief Remove a name of an image, and with the last one also the image
 * @memberof ocre_context
 *
 * The image of a container is not removed, even if the container is not running, because it could not be started again.
 * Remove the container first.
 *
 * @param context A pointer to the context with the image
 * @param name The name of the image. With its digest, the image is removed with all its names.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_IN_USE if it returns 1, and
 * OCRE_ERROR_NOT_FOUND if there is no such image
 *
 * @return 0 on success, 1 if a container uses the image, or if images are being saved, negative on failure
 */
int ocre_context_remove_image(struct ocre_context *context, const char *name, struct ocre_error *error);

/**
 * @brief Remove the images that have no name anymore, and that no container uses
 * @memberof ocre_context
 *
 * @param context A pointer to the context with the images
 * @param all Also the ones that have a name
 * @param dry_run Remove nothing, and only call the callback
 * @param callback Called once for each image, after it was removed. It only has the digest, the size, and the first
 * name if it had one. It is only valid until it returns. Must not be NULL, and must not use the
 * context.
 * @param arg Passed to the callback
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_IN_USE if it returns 1
 *
 * @return 0 on success, 1 if images are being saved, negative on failure. Some images can already be removed then.
 */
int ocre_context_prune_images(struct ocre_context *context, bool all, bool dry_run,
			      void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			      struct ocre_error *error);

/**
 * @brief List the images
 * @memberof ocre_context
 *
 * @param context A pointer to the context with the images
 * @param name Only this image: its name or its digest. Can be NULL for all of them.
 * @param callback Called for each name of an image, and once for an image without a name, in no particular order. It is
 * only valid until it returns. Must not be NULL, and must not use the context.
 * @param arg Passed to the callback
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is no image with this
 * name
 *
 * @return 0 on success, negative on failure, also if there is no image with this name
 */
int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			    struct ocre_error *error);

/**
 * @brief List the volumes
 * @memberof ocre_context
 *
 * @param context A pointer to the context with the volumes
 * @param callback Called for each volume, in no particular order. The name is only valid until it returns. Must not be
 * NULL, and must not use the context.
 * @param arg Passed to the callback
 * @param[out] error Why it failed, or NULL if you do not need it.
 *
 * @return 0 on success, negative on failure
 */
int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg,
			     struct ocre_error *error);

/**
 * @brief Get the number of containers in the context
 * @memberof ocre_context
 *
 * @param context A pointer to the context in which to get the number of containers
 *
 * @return The number of containers in the context, negative on failure
 */
int ocre_context_get_container_count(struct ocre_context *context);

/**
 * @brief List the containers
 * @memberof ocre_context
 *
 * The callback can use the context, for example to get the pointer to a container with
 * ocre_context_get_container_by_id(). But a container can be removed or change its status at any moment, also while
 * this function runs.
 *
 * @param context A pointer to the context with the containers
 * @param id Only this container. Can be NULL for all of them.
 * @param callback Called for each container. The oldest one is first. The information is only valid until it returns.
 * @param arg Passed to the callback
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_FOUND if there is no container with
 * this ID
 *
 * @return 0 on success, negative on failure, also if there is no container with this ID
 */
int ocre_context_get_containers(struct ocre_context *context, const char *id,
				void (*callback)(void *arg, const struct ocre_container_info *info), void *arg,
				struct ocre_error *error);

/**
 * @brief Get the working directory of the context
 * @memberof ocre_context
 *
 * Returns a pointer to a C string containing the working directory. This string is owned by the context and is valid
 * until the context is destroyed. Should not be modified or freed by the caller.
 *
 * @param context A pointer to the context in which to get the working directory
 *
 * @return A pointer to the working directory string, or NULL on failure
 */
const char *ocre_context_get_working_directory(const struct ocre_context *context);

#endif /* OCRE_CONTEXT_H */
