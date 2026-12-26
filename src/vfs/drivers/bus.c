/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/common.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "bus.h"

LOG_MODULE_REGISTER(vfs_bus, CONFIG_OCRE_LOG_LEVEL);

#define BUSES_DIR   "/buses/"
#define DEFAULT_BUS "default"

int ocre_vfs_bus_check_name(const char *name)
{
	if (strlen(name) > OCRE_VFS_BUS_NAME_MAX) {
		return -ENAMETOOLONG;
	}

	return ocre_is_valid_name(name) ? 0 : -EINVAL;
}

int ocre_vfs_bus_init(struct ocre_vfs_bus *bus, const struct ocre_vfs_options *options)
{
	const char *workdir = ocre_vfs_context_workdir(options);
	const char *name = ocre_vfs_option(options, "bus");

	*bus = (struct ocre_vfs_bus){0};

	if (!name) {
		name = DEFAULT_BUS;
	}

	int rc = ocre_vfs_bus_check_name(name);
	if (rc) {
		LOG_ERR("Invalid name of a bus: '%s'", name);
		return rc;
	}

	if (!workdir) {
		LOG_ERR("A bus needs a context");
		return -EINVAL;
	}

	bus->directory = malloc(strlen(workdir) + strlen(BUSES_DIR) + strlen(name) + 1);
	if (!bus->directory) {
		return -ENOMEM;
	}

	sprintf(bus->directory, "%s" BUSES_DIR "%s", workdir, name);

	return 0;
}

void ocre_vfs_bus_deinit(struct ocre_vfs_bus *bus)
{
	free(bus->directory);
}
