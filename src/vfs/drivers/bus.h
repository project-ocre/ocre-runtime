/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_BUS_H
#define OCRE_VFS_BUS_H

#include <stddef.h>

#include <ocre/vfs.h>

/*
 * A bus is a group of names that containers use to find each other. Only containers of the same context, and with the
 * same bus in their options, are in the same one.
 *
 * This is what the drivers that connect containers have in common: the option, the names and the list. How the
 * containers then reach each other is not here. Check docs/vfs/Internals.md.
 *
 * A mount has one struct ocre_vfs_bus. The functions are only called by the functions of a driver, so they need no
 * lock. All of them return a negative errno value on failure.
 */

#define OCRE_VFS_BUS_NAME_MAX 64

struct ocre_vfs_bus {
	/* It identifies the bus: two mounts are in the same one if this text is the same. On Linux, this directory
	 * exists since the bus was used once. On Zephyr and NuttX, it never does. */
	char *directory;

	/* What was in the bus when somebody started to list it. Only for ocre_vfs_bus_readdir(). */
	char **names;
	size_t count;
};

/* Lists the names that are in use, for ocre_vfs_bus_readdir(). Each driver has its own function for this. It calls
 * add() with each name, in any order. The same one can be there more than once. If add() fails, it stops and returns
 * its error. */

typedef int (*ocre_vfs_bus_list_t)(const char *directory, int (*add)(void *arg, const char *name), void *arg);

/* Finds out the bus of a mount, from its option "bus" and its context. For mount(). It does not create anything in the
 * system. ocre_vfs_bus_deinit() frees it, also after a failure. */

int ocre_vfs_bus_init(struct ocre_vfs_bus *bus, const struct ocre_vfs_options *options);

/* Frees what the bus has. For unmount(). */

void ocre_vfs_bus_deinit(struct ocre_vfs_bus *bus);

/* Checks a name that comes from the options or from the container, such as the one of a topic: -EINVAL or
 * -ENAMETOOLONG. The rules are the same as for the names of containers and volumes. So a name cannot leave the bus, and
 * what starts with a dot is free for other uses. */

int ocre_vfs_bus_check_name(const char *name);

/* Does what readdir() of a driver has to do for the directory of the bus. Each name is there once, in alphabetical
 * order. The list is made for the index 0, so it does not change until the last index. */

int ocre_vfs_bus_readdir(struct ocre_vfs_bus *bus, ocre_vfs_bus_list_t list, unsigned int index, char *name,
			 size_t size);

#endif /* OCRE_VFS_BUS_H */
