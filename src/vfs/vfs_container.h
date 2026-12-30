/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_CONTAINER_H
#define OCRE_VFS_CONTAINER_H

#include <ocre/vfs.h>

/**
 * @file
 * @brief The virtual files of one container
 *
 * This is the interface between the core and the code that serves the files of a container for the runtime engine,
 * src/runtime/wamr-wasip1/wasi_vfs.c. It is not for the drivers, and it is not public: it follows what that code needs,
 * and changes with it.
 *
 * All the functions that return int or ssize_t return a negative errno value on failure.
 */

/** The virtual files of one container. Create it with ocre_vfs_create(). */
struct ocre_vfs;

/** One of the devices of a container, from ocre_vfs_find() */
struct ocre_vfs_mount;

/** The driver for the files of the image. A user cannot choose it, because only Ocre knows what is in the image. */
#define OCRE_VFS_IMAGE_DRIVER "image"

/** A file of an image */
struct ocre_vfs_image_file {
	const char *path;	 /**< The real one, if there are links. Without a '/' at the start */
	enum ocre_vfs_type type; /**< A regular file or a directory */
	const char *layer_path;	 /**< The file of the host where the content is */
	uint64_t offset;	 /**< Where it begins there */
	uint64_t size;
};

/** The files of an image. Who gives them has more members after these ones. */
struct ocre_vfs_image {
	/** Look for a file, and follow the links */
	int (*find)(const struct ocre_vfs_image *image, const char *path, struct ocre_vfs_image_file *file);

	/** Get the name of an entry of a directory, whose path comes from find(). -ENOENT after the last one. */
	int (*list)(const struct ocre_vfs_image *image, const char *path, unsigned int index, char *name, size_t size);
};

/**
 * @brief Forget all the virtual files, because the program that had them is gone
 *
 * On NuttX, the variables stay when a program ends. Without this, the next one would wait for threads that are gone.
 */
void ocre_vfs_forget(void);

/** Where a path is, compared with what is mounted */
enum ocre_vfs_place {
	OCRE_VFS_OUTSIDE, /**< Not a virtual file, and nothing is mounted below it */
	OCRE_VFS_ABOVE,	  /**< Not a virtual file, but something is mounted below it */
	OCRE_VFS_INSIDE,  /**< Served by a driver */
};

/**
 * @brief Mount all the devices of a container
 *
 * Each device is a text like "PATH=DRIVER[,OPTION[=VALUE]]...". A backslash takes away the meaning of the next
 * character.
 *
 * context_workdir is the working directory of the context, for the drivers that connect its containers. It can be NULL,
 * and then these drivers cannot be used.
 *
 * give_up() tells if the thread that waits has to stop waiting, which then fails with -EINTR. It gets the caller that
 * was given to the function that waits. If its answer changes, call ocre_vfs_wake(). Without this, it takes up to one
 * second. It can be NULL.
 *
 * error gets the reason of a failure. It must be empty, and can be NULL. Check ocre_error_set().
 *
 * @return The virtual files, or NULL on failure
 */
struct ocre_vfs *ocre_vfs_create(const char *const *devices, const char *context_workdir, bool (*give_up)(void *caller),
				 struct ocre_error *error);

/**
 * @brief The same for a container that has the files of its image
 *
 * The devices "PATH=image,src=PATH_IN_THE_IMAGE" are only possible with this.
 *
 * @param image The files. They must stay there until ocre_vfs_destroy(). NULL if there are none.
 */
struct ocre_vfs *ocre_vfs_create_with_image(const char *const *devices, const struct ocre_vfs_image *image,
					    const char *context_workdir, bool (*give_up)(void *caller),
					    struct ocre_error *error);

/**
 * @brief Tell if two containers cannot exist together, because a device of both is the same
 *
 * Only for the drivers with conflict(). It does not mount anything. Only on Linux, where nobody holds the devices of a
 * container that does not run.
 *
 * @param devices The ones of a new container, as in ocre_vfs_create(). What is wrong with them is not told here
 * @param others The ones of another container. NULL stands for one that has everything: then this tells if the new one
 * has to be compared at all
 * @param error The reason. Check ocre_error_set(). It is not set without others, or if there is no memory
 *
 * @return 0 if they can, -EBUSY if not, or -ENOMEM
 */
int ocre_vfs_conflict(const char *const *devices, const char *const *others, struct ocre_error *error);

/** A virtual file that the program of a container needs */
struct ocre_vfs_need {
	const char *name;	  /**< Only for the messages */
	const char *path;	  /**< Absolute, without "." and ".." */
	const char *protocol;	  /**< What the program does with it, such as "connection" */
	const char *const *words; /**< The words of the protocol, such as "ro", ending with NULL */
};

/** The result of ocre_vfs_check() if nothing is wrong */
enum ocre_vfs_fit {
	OCRE_VFS_FITS = 0, /**< The driver serves what is needed */
	OCRE_VFS_UNKNOWN,  /**< Possibly. The text for the user is in error, and it is only a warning */
	OCRE_VFS_MISSING,  /**< Nothing is mounted there. There is no text */
};

/**
 * @brief Compare what a program needs with what is mounted
 *
 * The driver has to serve the protocol with all the words of the need. If the program only reads or only writes, a file
 * for both directions fits too.
 *
 * @param vfs The virtual files of the container
 * @param need What the program needs
 * @param error What is wrong, or what cannot be known. It must be empty, and can be NULL.
 *
 * @return OCRE_VFS_FITS, OCRE_VFS_UNKNOWN or OCRE_VFS_MISSING, or -EPROTOTYPE if the driver serves something else
 */
int ocre_vfs_check(struct ocre_vfs *vfs, const struct ocre_vfs_need *need, struct ocre_error *error);

/**
 * @brief Find the drivers that can serve a protocol
 *
 * To help a user who has not mounted anything, and to find a driver with OCRE_VFS_REACHES_NOTHING.
 *
 * @param protocol Its name, without words
 * @param index 0 for the first one
 *
 * @return The driver, or NULL after the last one
 */
const struct ocre_vfs_driver *ocre_vfs_driver_for(const char *protocol, unsigned int index);

/** Unmount all the devices, and free everything */
void ocre_vfs_destroy(struct ocre_vfs *vfs);

/**
 * @brief Get a directory of the host that a driver wants to be served by the runtime engine
 *
 * For the rest of the functions, these directories are only names in a list.
 *
 * @return The path in the host, or NULL after the last one
 */
const char *ocre_vfs_directory(struct ocre_vfs *vfs, unsigned int index, const char **path, bool *read_only);

/** From now on, files can be waited for. Call it when the container starts. */
void ocre_vfs_start(struct ocre_vfs *vfs);

/** From now on, everything that waits fails with -EINTR. Call it when the container has to end. */
void ocre_vfs_interrupt(struct ocre_vfs *vfs);

/** Make everything that waits check again if it has to */
void ocre_vfs_wake(struct ocre_vfs *vfs);

/**
 * @brief Join two paths
 *
 * Joins base, which is absolute, and path, and removes "." and "..". It fails with -EPERM if the result is above base.
 * The result has to be freed.
 */
int ocre_vfs_join(const char *base, const char *path, size_t path_len, char **result);

/**
 * @brief Find where a path is
 *
 * The path is absolute, without "." and "..". If it is inside a mount, this also gives the mount, and the path relative
 * to it.
 */
enum ocre_vfs_place ocre_vfs_find(struct ocre_vfs *vfs, const char *path, const struct ocre_vfs_mount **mount,
				  const char **relative);

/**
 * @brief List what is mounted below a path
 *
 * These are the names of what is mounted exactly one level below path, and of the directories that lead to other
 * mounts.
 *
 * @return 0, or -ENOENT after the last one
 */
int ocre_vfs_child(struct ocre_vfs *vfs, const char *path, unsigned int index, char *name, size_t size);

/** Tell if ocre_vfs_child() has this name for this path */
bool ocre_vfs_has_child(struct ocre_vfs *vfs, const char *path, const char *name, size_t name_len);

/** Tell if nothing inside a mount can ever be changed, as on a read-only disk */
bool ocre_vfs_is_read_only(const struct ocre_vfs_mount *mount);

/** Get information about a path inside a mount, without opening it */
int ocre_vfs_path_stat(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path,
		       struct ocre_vfs_stat *st);

/** Get the name of an entry of a directory inside a mount. Returns -ENOENT after the last one. */
int ocre_vfs_readdir(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, unsigned int index,
		     char *name, size_t size);

/**
 * @brief Open a file inside a mount
 *
 * The flags are the ones of OCRE_VFS_READ. Without nonblock, this waits if the driver has to wait.
 *
 * A file is freed when it is closed and nobody else is using it.
 */
int ocre_vfs_open(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, int flags, bool nonblock,
		  void *caller, struct ocre_vfs_file **file);

/** Accept a client of a file that is a server. The client is a new file. */
int ocre_vfs_accept(struct ocre_vfs_file *file, bool nonblock, void *caller, struct ocre_vfs_file **client);

/** Close a file. This wakes up who is waiting for it. */
void ocre_vfs_close(struct ocre_vfs_file *file);

/** Use a file for some time, so that it is not freed if another thread closes it */
void ocre_vfs_get(struct ocre_vfs_file *file);

/** The opposite of ocre_vfs_get() */
void ocre_vfs_put(struct ocre_vfs_file *file);

/** Instead of an offset: use the position of the file, and move it behind what was read or written. The same file in
 * another thread cannot come in between. */
#define OCRE_VFS_POSITION UINT64_MAX

/** Instead of an offset, only to write: the same, but at the end of the file */
#define OCRE_VFS_END	  (UINT64_MAX - 1)

/** Read from a file. The offset is only for regular files. Returns the number of bytes. */
ssize_t ocre_vfs_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset, bool nonblock,
		      void *caller);

/** Write to a file. The offset is only for regular files. Returns the number of bytes. */
ssize_t ocre_vfs_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset, bool nonblock,
		       void *caller);

/**
 * @brief Move the position of a regular file, as lseek() does
 *
 * @param file The file
 * @param delta How far from the start, from the position or from the end
 * @param whence SEEK_SET, SEEK_CUR or SEEK_END
 * @param[out] position The new position
 */
int ocre_vfs_seek(struct ocre_vfs_file *file, int64_t delta, int whence, uint64_t *position);

/** End one direction of a connection, or both, as shutdown() does */
int ocre_vfs_shutdown(struct ocre_vfs_file *file, int how);

/** Change the size of a file */
int ocre_vfs_truncate(struct ocre_vfs_file *file, uint64_t size);

/** Save what was written to a file, as fsync() does. Returns 0 if the driver has nothing to save. */
int ocre_vfs_sync(struct ocre_vfs_file *file);

/** Get information about an open file */
int ocre_vfs_file_stat(struct ocre_vfs_file *file, struct ocre_vfs_stat *st);

/** A time limit that never ends */
#define OCRE_VFS_FOREVER INT64_MAX

/**
 * @brief How to wake up a thread that waits for the virtual files and for other things together
 *
 * To wait for several files:
 *
 * @code
 * for (;;) {
 *     generation = ocre_vfs_generation(vfs);
 *     // ocre_vfs_poll() each file, and stop if one is ready
 *     ocre_vfs_wait(vfs, generation, the_shortest_timeout, caller);
 * }
 * @endcode
 *
 * If other things have to be waited for at the same time, call something like poll() between ocre_vfs_wait_begin() and
 * ocre_vfs_wait_end(), instead of ocre_vfs_wait(). The waker has to make it return.
 */
struct ocre_vfs_waker {
	void (*raise)(void *arg); /**< Called when something changes */
	void (*drain)(void *arg); /**< Called when everybody has noticed it */
	void *arg;		  /**< Given to both functions */
};

/** Ask what can be done with a file now, as OCRE_VFS_READ. Also gives when to ask again at the latest. */
int ocre_vfs_poll(struct ocre_vfs_file *file, int64_t *timeout);

/** Get a number that changes each time that something changes in a file */
uint32_t ocre_vfs_generation(struct ocre_vfs *vfs);

/** Wait until the generation is not this one anymore, or for the time limit. It also returns 0 after one second, so
 * call it in a loop. */
int ocre_vfs_wait(struct ocre_vfs *vfs, uint32_t generation, int64_t timeout, void *caller);

/** Set the waker for ocre_vfs_wait_begin() */
void ocre_vfs_set_waker(struct ocre_vfs *vfs, const struct ocre_vfs_waker *waker);

/** Begin to wait with the waker. Returns 0 if the caller waits now: it calls ocre_vfs_wait_end() later. Returns 1 if
 * something has already changed, or -EINTR if the container has to end: then do not call ocre_vfs_wait_end(). */
int ocre_vfs_wait_begin(struct ocre_vfs *vfs, uint32_t generation);

/** End to wait with the waker */
void ocre_vfs_wait_end(struct ocre_vfs *vfs);

#endif /* OCRE_VFS_CONTAINER_H */
