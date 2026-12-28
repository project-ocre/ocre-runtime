/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_BUS_DIRECTORY_H
#define OCRE_BUS_DIRECTORY_H

#include <stdbool.h>

/** Length of the ID of a member: hexadecimal digits */
#define OCRE_VFS_BUS_ID_LEN 16

/** At the end of the name of the second file next to the one of the member */
#define OCRE_VFS_BUS_BACK   ".back"

/**
 * @file
 * @brief The members of a bus, on Linux
 *
 * There is no process that knows all of them, because each container has its own one. So each member is a file in the
 * directory of the bus. This is its path, without the space, and an example:
 *
 *     WORKDIR/buses/BUS/NAME,ROLE ID
 *     WORKDIR/buses/default/temperature,r0123456789abcdef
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

/**
 * @brief Add a member
 *
 * This also removes the files that others left.
 *
 * @param directory The one of struct ocre_vfs_bus. It is created if needed.
 * @param name It must be valid, or empty for a member without one. Check ocre_vfs_bus_check_name().
 * @param role A letter that each driver chooses, so several drivers can use the same bus
 * @param[out] path The path of the file. Only valid on success.
 *
 * @return The descriptor of its pipe, which does not wait, or a negative errno value. It has to be given to
 * ocre_vfs_bus_leave(), together with the path.
 */
int ocre_vfs_bus_join(const char *directory, const char *name, char role, char **path);

/**
 * @brief Remove a member: its file, its pipe with what is still in it, and the path
 *
 * @param fd What ocre_vfs_bus_join() returned. It is closed.
 * @param path The path that it stored. It is freed.
 */
void ocre_vfs_bus_leave(int fd, char *path);

/**
 * @brief Call a function with each member of a bus
 *
 * This also removes the files of the members that it finds without a lock.
 *
 * @param directory The one of struct ocre_vfs_bus. If it does not exist, there are no members, and this is a success.
 * @param function It is called until it does not return 0. The name, the ID and the descriptor are only valid during
 * the call. If it is NULL, this only removes what others left.
 * @param filter Chooses the members. If it is NULL, all of them.
 * @param arg For both functions
 *
 * @return The last value of function(). If one of the members cannot be opened, this continues with the others, and
 * then returns the error, a negative errno value.
 */
int ocre_vfs_bus_for_each(const char *directory,
			  int (*function)(void *arg, const char *name, char role, const char *id, int fd),
			  bool (*filter)(void *arg, const char *name, char role), void *arg);

#endif /* OCRE_BUS_DIRECTORY_H */
