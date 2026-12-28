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

/**
 * @file
 * @brief A bus is a group of names that containers use to find each other
 *
 * Only containers of the same context, and with the same bus in their options, are in the same one.
 *
 * This is what the drivers that connect containers have in common: the option and the names. How the
 * containers then reach each other is not here. Check docs/how-it-works/VirtualFiles.md.
 *
 * A mount has one struct ocre_vfs_bus. The functions are only called by the functions of a driver, so they need no
 * lock. All of them return a negative errno value on failure.
 */

/** Maximum length of a name, without the zero byte at its end */
#define OCRE_VFS_BUS_NAME_MAX 64

/** The bus of a mount */
struct ocre_vfs_bus {
	/** It identifies the bus: two mounts are in the same one if this text is the same. On Linux, this directory
	 * exists since the bus was used once. On Zephyr and NuttX, it never does. */
	char *directory;
};

/**
 * @brief Find out the bus of a mount, from its option "bus" and its context. For mount().
 *
 * It does not create anything in the system.
 *
 * @param[out] bus The bus. ocre_vfs_bus_deinit() frees it, also after a failure.
 * @param options What mount() got
 * @param error What mount() got
 */
int ocre_vfs_bus_init(struct ocre_vfs_bus *bus, const struct ocre_vfs_options *options, struct ocre_error *error);

/** Free what the bus has. For unmount(). */
void ocre_vfs_bus_deinit(struct ocre_vfs_bus *bus);

/**
 * @brief Check a name that comes from the options or from the container, such as the one of a topic
 *
 * The rules are the same as for the names of containers and volumes. So a name cannot leave the bus, and what starts
 * with a dot is free for other uses.
 *
 * @return 0 if it is valid. Otherwise -EINVAL or -ENAMETOOLONG.
 */
int ocre_vfs_bus_check_name(const char *name);

#endif /* OCRE_VFS_BUS_H */
