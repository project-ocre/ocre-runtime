/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_H
#define OCRE_VFS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <ocre/error.h>

/**
 * @file vfs.h
 * @brief Drivers of virtual files
 *
 * A driver provides files that look like regular files in a container, but that are served by functions of the host.
 * The container uses them with its C library: open, read, write, poll, stat, readdir...
 *
 * They are mounted when a container is created, with a text like "/dev/name=driver,option=value": the path, the name
 * of the driver and its options.
 *
 * This interface is experimental: it can still change in a later version of Ocre.
 *
 * Rules for all the functions of a driver:
 * - They must never block. If there is nothing to read or no room to write, return -EAGAIN. Ocre waits, and calls again
 *   after ocre_vfs_notify() or after the time given by poll(). In this way, the container can always be killed.
 * - They return a negative errno value on failure.
 * - Ocre never calls two of them at the same time for the same container. State that is shared between containers, or
 *   with other threads of the driver, needs its own protection.
 * - What comes from the container cannot be trusted.
 */

/** What can be done with a file. Used to open and to poll it. */
enum {
	OCRE_VFS_READ = 1 << 0,	  /**< Open for reading, or there is something to read */
	OCRE_VFS_WRITE = 1 << 1,  /**< Open for writing, or there is room to write */
	OCRE_VFS_HANGUP = 1 << 2, /**< Only for poll: the other end was closed */
	OCRE_VFS_CREATE = 1 << 3, /**< Only for open: create it if it does not exist */
	OCRE_VFS_TRUNC = 1 << 4,  /**< Only for open: discard the contents */
	OCRE_VFS_APPEND = 1 << 5, /**< Only for open: write at the end */
};

/** What the container sees with stat() */
enum ocre_vfs_type {
	OCRE_VFS_CHARACTER_DEVICE = 0, /**< No position: reads and writes ignore the offset */
	OCRE_VFS_REGULAR_FILE,	       /**< It has a size and a position */
	OCRE_VFS_DIRECTORY,	       /**< The driver needs readdir() */
	OCRE_VFS_SOCKET_STREAM,	       /**< send(), recv() and shutdown() also work. No position */
	OCRE_VFS_SOCKET_DGRAM,	       /**< The same, but each read and each write is one datagram */
};

/** Information about a file. Before calling the driver, Ocre sets it to a character device, and the rest to 0. */
struct ocre_vfs_stat {
	enum ocre_vfs_type type; /**< Type of the file */
	uint64_t size;		 /**< In bytes. Only for a regular file */
	uint64_t mtime;		 /**< Time of the last change, in nanoseconds since 1970, or 0 */
	uint64_t id;		 /**< Number of the file (st_ino). With 0, Ocre makes one from the path */
};

/** An open file */
struct ocre_vfs_file {
	void *data; /**< For the driver. NULL when open() is called for the first time */
	int flags;  /**< How it was opened */
};

/** Options given when mounting */
struct ocre_vfs_options;

/**
 * @brief Get the value of an option
 *
 * @param options What mount() got
 * @param name Name of the option
 *
 * @return the value, "" if the option was given without a value, or NULL if it was not given. It is only valid until
 * mount() returns, so copy it if you need it later.
 */
const char *ocre_vfs_option(const struct ocre_vfs_options *options, const char *name);

/**
 * @brief Get the value of an option that is a number
 *
 * It is decimal, or hexadecimal if it starts with "0x".
 *
 * @param options What mount() got
 * @param name Name of the option
 * @param min The smallest value that is valid
 * @param max The largest one
 * @param[out] value Not changed if the option was not given
 * @param error What mount() got. If this fails, it has the reason
 *
 * @return 0 on success, also if the option was not given, or -EINVAL if it is not a number between min and max
 */
int ocre_vfs_option_number(const struct ocre_vfs_options *options, const char *name, uint64_t min, uint64_t max,
			   uint64_t *value, struct ocre_error *error);

/**
 * @brief Get the working directory of the context that the container belongs to
 *
 * Only a driver that connects containers needs this, to keep the contexts separate: only containers of the same context
 * may reach each other. All the containers of a context have the same working directory, also on Linux, where each of
 * them can be in its own process. The ones of another context have another one.
 *
 * The driver can use the text as a name, or create its own directory there, to find the other processes. It must not
 * give the container access to this directory, because it also has the images and the files of the other containers.
 *
 * To be called by mount(). Copy the text if it is needed later.
 *
 * @param options What mount() got
 *
 * @return the path, which can be relative, and is only valid until mount() returns. NULL if the container does not
 * belong to a context. Then a driver that needs it has to fail.
 */
const char *ocre_vfs_context_workdir(const struct ocre_vfs_options *options);

/** What a driver is like */
enum {
	/**
	 * A container cannot do any harm with its files, and cannot find out anything with them. If an image needs one
	 * of its protocols, Ocre mounts it without asking the user.
	 */
	OCRE_VFS_REACHES_NOTHING = 1 << 0,

	/** Nothing in it can ever be changed. A container that tries it gets the error EROFS, as on a read-only disk.
	 */
	OCRE_VFS_READ_ONLY = 1 << 1,
};

/** A driver: its name, its options and its functions */
struct ocre_vfs_driver {
	/** Name of the driver, as in "PATH=NAME" */
	const char *name;

	/** Names of the options, ending with NULL. Others are refused. Can be NULL */
	const char *const *options;

	/**
	 * Called when a container is created. Check the options here. The pointer stored in mnt is given to the other
	 * functions. Can be NULL.
	 *
	 * If it fails, tell the user why with ocre_error_set(). Otherwise, the user only gets the text of the errno
	 * value. error can be NULL.
	 */
	int (*mount)(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error);

	/** Called when the container is removed. All its files were closed. Can be NULL. */
	void (*unmount)(void *mnt);

	/**
	 * If the mount point is a directory of the host, return its path. Then the engine serves it, and does not call
	 * the functions below. Called after mount(). The path must be valid until unmount(). NULL if it never is.
	 */
	const char *(*directory)(void *mnt, bool *read_only);

	/**
	 * Open a file. The path is relative to the mount point: it is "" for the mount point itself, and never has "."
	 * or "..".
	 *
	 * If it takes time, like connecting to a server, return -EAGAIN. It is called again with the same file after
	 * ocre_vfs_notify(), after the time that poll() gave, and at least once each second, until it returns
	 * something else. This can be before it is ready: then return -EAGAIN again. If the container does not want to
	 * wait, it is not called again, and read(), write() and poll() have to handle this. close() is called also if
	 * it fails after returning -EAGAIN.
	 *
	 * Can be NULL if there is nothing to do.
	 */
	int (*open)(void *mnt, const char *path, struct ocre_vfs_file *file);

	/** Close a file. After this, do not call ocre_vfs_notify() with it. Can be NULL. */
	void (*close)(struct ocre_vfs_file *file);

	/**
	 * Read. Returns 0 at the end of the file. Each read of the container is one call, so a driver of messages can
	 * return one message each time. NULL if it cannot be read.
	 */
	ssize_t (*read)(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset);

	/** Write. Can write less than size. NULL if it cannot be written. */
	ssize_t (*write)(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset);

	/**
	 * Tell what can be done now without waiting: OCRE_VFS_READ, OCRE_VFS_WRITE and OCRE_VFS_HANGUP.
	 *
	 * If this changes by itself after some time, store the time in timeout, in nanoseconds. Otherwise call
	 * ocre_vfs_notify() when it changes. NULL if it is always ready.
	 */
	int (*poll)(struct ocre_vfs_file *file, int64_t *timeout);

	/** Accept a connection. Works like open() for client, but the client must be ready to use. NULL if not a server
	 */
	int (*accept)(struct ocre_vfs_file *file, struct ocre_vfs_file *client);

	/** Stop reading (OCRE_VFS_READ) or writing (OCRE_VFS_WRITE). Can be NULL */
	int (*shutdown)(struct ocre_vfs_file *file, int how);

	/** Change the size of a regular file. Can be NULL */
	int (*truncate)(struct ocre_vfs_file *file, uint64_t size);

	/**
	 * Save what was written, as fsync() does: after it returns 0, the data is where a loss of power does not reach
	 * it. NULL if there is nothing to save: then fsync() of the container succeeds.
	 */
	int (*sync)(struct ocre_vfs_file *file);

	/** Get information about a path. If NULL, the mount point is a character device and there is nothing below it
	 */
	int (*stat)(void *mnt, const char *path, struct ocre_vfs_stat *st);

	/** Get information about an open file. If NULL, stat() is called with its path */
	int (*file_stat)(struct ocre_vfs_file *file, struct ocre_vfs_stat *st);

	/** Get the name of an entry of a directory, or -ENOENT after the last one. NULL if there are no directories */
	int (*readdir)(void *mnt, const char *path, unsigned int index, char *name, size_t size);

	/**
	 * Tell if two mounts use the same thing, which only one container can have, such as a pin. The first one is of
	 * a new container, and the other one of a container that exists, but does not have to run. Nothing is mounted
	 * for this. Return -EBUSY and set the error if it is the same, and 0 if not, or if one of them does not exist
	 * now.
	 *
	 * Only the programs of Linux call this, because there each container has its own process, and no process while
	 * it is stopped. Everywhere else, mount() finds this out. NULL if containers can share everything.
	 */
	int (*conflict)(const struct ocre_vfs_options *options, const struct ocre_vfs_options *other,
			struct ocre_error *error);

	/**
	 * Names of the protocols that it can serve, ending with NULL. A protocol says what a container can do with the
	 * files, such as "connection". An image needs a protocol, and not a driver. The name of your own protocol has a
	 * dot, such as "com.example.camera". If this is NULL, the only one is the name of the driver.
	 */
	const char *const *protocols;

	/**
	 * Get the protocol of a mount, with its words, such as "connection,ro". Called after mount(). The text must be
	 * valid until unmount(). If NULL, it is always the first one of the list, without words.
	 */
	const char *(*protocol)(void *mnt);

	/** OCRE_VFS_REACHES_NOTHING and OCRE_VFS_READ_ONLY, or 0 */
	unsigned int flags;
};

/**
 * @brief Add a driver
 *
 * The drivers of Ocre do not need this. The driver must exist until the process ends. Call this before creating any
 * container, and not from two threads at the same time.
 *
 * @param driver The driver. It needs at least a name.
 *
 * @return 0 on success, also if it was already added, -EEXIST if another driver has this name, or another negative
 * errno value
 */
int ocre_vfs_register_driver(const struct ocre_vfs_driver *driver);

/**
 * @brief Tell that what poll() returns can be different now
 *
 * Can be called from any thread, also from the functions of the driver, but not from an interrupt.
 *
 * @param file A file that is open, or that is being opened
 */
void ocre_vfs_notify(struct ocre_vfs_file *file);

/**
 * @brief Call ocre_vfs_notify() when a file descriptor of the host is ready
 *
 * To be used by poll(), for a driver that uses sockets or files of the host. It happens only once: poll() is called
 * again after it, and can call this again. There is only one file descriptor for each file: another call replaces it.
 * If this leaves out an event, ocre_vfs_notify() is called too, because another thread can wait for it.
 *
 * @param file The file that poll() got
 * @param fd File descriptor of the host. Call ocre_vfs_unwatch() before closing it
 * @param events OCRE_VFS_READ, OCRE_VFS_WRITE or both
 * @param[in,out] timeout The one of poll(). It is reduced if there are not enough resources to watch
 */
void ocre_vfs_watch(struct ocre_vfs_file *file, int fd, int events, int64_t *timeout);

/**
 * @brief Stop using the file descriptor given to ocre_vfs_watch()
 *
 * It can also be called if there is none. After it returns, the file descriptor can be closed.
 *
 * @param file The file that was given to ocre_vfs_watch()
 */
void ocre_vfs_unwatch(struct ocre_vfs_file *file);

/** Current time in nanoseconds. It never goes back, and it is not related to the date. */
int64_t ocre_vfs_now(void);

#endif /* OCRE_VFS_H */
