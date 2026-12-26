/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_BUS_DIRECTORY_H
#define OCRE_BUS_DIRECTORY_H

#include <stdbool.h>

/* The ID of a member: hexadecimal digits */

#define OCRE_VFS_BUS_ID_LEN 16

/* At the end of the name of the second file next to the one of the member */

#define OCRE_VFS_BUS_BACK   ".back"

/*
 * The members of a bus, on Linux. There is no process that knows all of them, because each container has its own one.
 * So each member is a file in the directory of the bus:
 *
 *   WORKDIR/buses/BUS/NAME,ROLE ID        for example buses/default/temperature,r0123456789abcdef
 *
 * It is a pipe with a name (FIFO), so others can send something to this member. It never waits for its other end,
 * because it is always open for reading and writing. The data is only in the memory of the kernel.
 *
 * A member can also have a socket, or two more pipes, for connections. They are next to the file, and their names are a
 * dot and the same ID. The member itself creates and removes them.
 *
 * The member keeps the file locked. The kernel removes the lock when its process ends, also after a crash. A file
 * without a lock belongs to nobody, and who finds it removes it, with the ones next to it.
 *
 * No ID is used twice. So who removes the files of an old member never removes the ones of a new one.
 *
 * All the functions return a negative errno value on failure.
 */

/* Adds a member. directory is the one of struct ocre_vfs_bus, and is created if needed. The name must be valid, or
 * empty for a member without one. The role is a letter that each driver chooses, so several drivers can use the same
 * bus. Also removes the files that others left.
 *
 * Returns the descriptor of its pipe, which does not wait, and stores the path of the file. Both have to be given to
 * ocre_vfs_bus_leave(). */

int ocre_vfs_bus_join(const char *directory, const char *name, char role, char **path);

/* Removes a member: its file, its pipe with what is still in it, and the path */

void ocre_vfs_bus_leave(int fd, char *path);

/* Calls function() with each member that filter() accepts, or all of them if it is NULL, until it does not return 0,
 * and returns this value. The ID and the descriptor are only valid during the call. If one of the members cannot be
 * opened, continues with the others, and then returns the error. */

int ocre_vfs_bus_for_each(const char *directory,
			  int (*function)(void *arg, const char *name, char role, const char *id, int fd),
			  bool (*filter)(void *arg, const char *name, char role), void *arg);

#endif /* OCRE_BUS_DIRECTORY_H */
