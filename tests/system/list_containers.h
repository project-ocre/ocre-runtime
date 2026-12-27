/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_LIST_CONTAINERS_H
#define OCRE_TEST_LIST_CONTAINERS_H

#include <ocre/ocre.h>

struct container_list {
	struct ocre_context *context;
	struct ocre_container **containers;
	int count;
	int max_size;
};

static inline void add_to_container_list(void *arg, const struct ocre_container_info *info)
{
	struct container_list *list = arg;

	/* This also tests that a callback can use the context */

	struct ocre_container *container = ocre_context_get_container_by_id(list->context, info->id, NULL);

	if (container && list->count < list->max_size) {
		list->containers[list->count++] = container;
	}
}

/* Get pointers to the containers, from the oldest to the newest. Returns how many, or negative on failure. */
static inline int list_containers(struct ocre_context *context, struct ocre_container **containers, int max_size)
{
	struct container_list list = {.context = context, .containers = containers, .max_size = max_size};

	return ocre_context_get_containers(context, NULL, add_to_container_list, &list, NULL) ? -1 : list.count;
}

#endif /* OCRE_TEST_LIST_CONTAINERS_H */
