/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_CONTAINER_H
#define OCRE_VFS_CONTAINER_H

#include <ocre/vfs.h>

/*
 * The virtual files of one container. This is the interface for the runtime engines, not for the drivers.
 *
 * All the functions that return int or ssize_t return a negative errno value on failure.
 */

struct ocre_vfs;
struct ocre_vfs_mount;

enum ocre_vfs_place {
	OCRE_VFS_OUTSIDE, /* Not a virtual file, and nothing is mounted below it */
	OCRE_VFS_ABOVE,	  /* Not a virtual file, but something is mounted below it */
	OCRE_VFS_INSIDE,  /* Served by a driver */
};

/* Mounts all the devices, "PATH=DRIVER[,OPTION[=VALUE]]...". A '\' takes away the meaning of the next character.
 *
 * context_workdir is the working directory of the context, for the drivers that connect its containers. Can be NULL,
 * and then these cannot be used.
 *
 * give_up() tells if the thread that waits has to stop waiting, which then fails with -EINTR. It gets the caller given
 * to the functions that wait. If the answer changes, call ocre_vfs_wake(). Without this, it takes up to one second. Can
 * be NULL. */

struct ocre_vfs *ocre_vfs_create(const char *const *devices, const char *context_workdir,
				 bool (*give_up)(void *caller));
void ocre_vfs_destroy(struct ocre_vfs *vfs);

/* Reserves a path which is not served by a driver, like a directory of the host. It is only listed. */

int ocre_vfs_reserve(struct ocre_vfs *vfs, const char *path);

/* Directories of the host that a driver wants to be served by the engine. For the rest of the functions, they are the
 * same as the reserved ones. Returns the path in the host, or NULL after the last one. */

const char *ocre_vfs_directory(struct ocre_vfs *vfs, unsigned int index, const char **path, bool *read_only);

/* Between start and interrupt, files can be waited for. After interrupt, everything that waits fails with -EINTR. */

void ocre_vfs_start(struct ocre_vfs *vfs);
void ocre_vfs_interrupt(struct ocre_vfs *vfs);

/* Everything that waits checks again if it has to */

void ocre_vfs_wake(struct ocre_vfs *vfs);

/* Joins base, which is absolute, and path, and removes "." and "..". Fails with -EPERM if it goes above base. The
 * result has to be freed. */

int ocre_vfs_join(const char *base, const char *path, size_t path_len, char **result);

/* Finds an absolute path without "." and "..". If it is inside a mount, also gives the path relative to it. */

enum ocre_vfs_place ocre_vfs_find(struct ocre_vfs *vfs, const char *path, const struct ocre_vfs_mount **mount,
				  const char **relative);

/* Names of what is mounted or reserved exactly one level below path, and of the directories that lead to other mounts.
 * Returns -ENOENT after the last one. */

int ocre_vfs_child(struct ocre_vfs *vfs, const char *path, unsigned int index, char *name, size_t size);
bool ocre_vfs_has_child(struct ocre_vfs *vfs, const char *path, const char *name, size_t name_len);

int ocre_vfs_stat(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, struct ocre_vfs_stat *st);
int ocre_vfs_readdir(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, unsigned int index,
		     char *name, size_t size);

/* A file is freed when it is closed and nobody else is using it. Closing it wakes up who is waiting for it. */

int ocre_vfs_open(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, int flags, bool nonblock,
		  void *caller, struct ocre_vfs_file **file);
int ocre_vfs_accept(struct ocre_vfs_file *file, bool nonblock, void *caller, struct ocre_vfs_file **client);
void ocre_vfs_close(struct ocre_vfs_file *file);
void ocre_vfs_get(struct ocre_vfs_file *file);
void ocre_vfs_put(struct ocre_vfs_file *file);

ssize_t ocre_vfs_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset, bool nonblock,
		      void *caller);
ssize_t ocre_vfs_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset, bool nonblock,
		       void *caller);
int ocre_vfs_shutdown(struct ocre_vfs_file *file, int how);
int ocre_vfs_truncate(struct ocre_vfs_file *file, uint64_t size);
int ocre_vfs_file_stat(struct ocre_vfs_file *file, struct ocre_vfs_stat *st);

/* Waiting for several files:
 *
 *   for (;;) {
 *       generation = ocre_vfs_generation(vfs);
 *       ocre_vfs_poll() each file; stop if one is ready
 *       ocre_vfs_wait(vfs, generation, the shortest timeout, caller);
 *   }
 *
 * If other things have to be waited for at the same time, call something like poll() between ocre_vfs_wait_begin() and
 * ocre_vfs_wait_end() instead of ocre_vfs_wait(). The waker has to make it return: raise() is called when something
 * changes, and drain() when everybody noticed. ocre_vfs_wait_begin() returns 1 if something already changed. Then
 * ocre_vfs_wait_end() must not be called. */

#define OCRE_VFS_FOREVER INT64_MAX

struct ocre_vfs_waker {
	void (*raise)(void *arg);
	void (*drain)(void *arg);
	void *arg;
};

int ocre_vfs_poll(struct ocre_vfs_file *file, int64_t *timeout);
uint32_t ocre_vfs_generation(struct ocre_vfs *vfs);
int ocre_vfs_wait(struct ocre_vfs *vfs, uint32_t generation, int64_t timeout, void *caller);
void ocre_vfs_set_waker(struct ocre_vfs *vfs, const struct ocre_vfs_waker *waker);
int ocre_vfs_wait_begin(struct ocre_vfs *vfs, uint32_t generation);
void ocre_vfs_wait_end(struct ocre_vfs *vfs);

#endif /* OCRE_VFS_CONTAINER_H */
