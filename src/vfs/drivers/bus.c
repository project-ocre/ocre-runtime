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

static void forget_names(struct ocre_vfs_bus *bus)
{
	for (size_t i = 0; i < bus->count; i++) {
		free(bus->names[i]);
	}

	free(bus->names);
	bus->names = NULL;
	bus->count = 0;
}

void ocre_vfs_bus_deinit(struct ocre_vfs_bus *bus)
{
	forget_names(bus);
	free(bus->directory);
}

/* Keeps them in order, to find the ones that are repeated */

static int add_name(void *arg, const char *name)
{
	struct ocre_vfs_bus *bus = arg;
	size_t first = 0;
	size_t last = bus->count;

	while (first < last) {
		size_t middle = first + (last - first) / 2;
		int order = strcmp(name, bus->names[middle]);

		if (!order) {
			return 0;
		}

		if (order < 0) {
			last = middle;
		} else {
			first = middle + 1;
		}
	}

	char **names = realloc(bus->names, (bus->count + 1) * sizeof(*names));
	if (!names) {
		return -ENOMEM;
	}

	bus->names = names;

	char *copy = strdup(name);
	if (!copy) {
		return -ENOMEM;
	}

	memmove(names + first + 1, names + first, (bus->count - first) * sizeof(*names));
	names[first] = copy;
	bus->count++;

	return 0;
}

int ocre_vfs_bus_readdir(struct ocre_vfs_bus *bus, ocre_vfs_bus_list_t list, unsigned int index, char *name,
			 size_t size)
{
	if (!index) {
		forget_names(bus);

		int rc = list(bus->directory, add_name, bus);
		if (rc) {
			return rc;
		}
	}

	if (index >= bus->count) {
		return -ENOENT;
	}

	return snprintf(name, size, "%s", bus->names[index]) < (int)size ? 0 : -ENAMETOOLONG;
}
