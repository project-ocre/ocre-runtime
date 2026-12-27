/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_REMOVE_ALL_H
#define OCRE_TEST_REMOVE_ALL_H

#include <stddef.h>

#include <ocre/ocre.h>

#include "list_containers.h"

/* On Linux, the containers of the programs stay in the working directory, so remove what is left. Returns 0 on success.
 */
static inline int remove_all_containers(void)
{
	int ret = 0;
	struct ocre_container *containers[1000];

	struct ocre_context *context = ocre_create_context(NULL, NULL);
	if (!context) {
		return -1;
	}

	int count = list_containers(context, containers, sizeof(containers) / sizeof(containers[0]));

	for (int i = 0; i < count; i++) {
		if (ocre_container_get_status(containers[i]) == OCRE_CONTAINER_STATUS_RUNNING) {
			ocre_container_kill(containers[i], NULL);
			ocre_container_wait(containers[i], NULL, -1, NULL);
		}

		/* It could have been removed automatically */

		if (ocre_context_remove_container(context, containers[i], NULL) &&
		    ocre_context_get_container_by_id(context, ocre_container_get_id(containers[i]), NULL)) {
			ret = -1;
		}
	}

	ocre_destroy_context(context);

	return count < 0 ? -1 : ret;
}

#endif /* OCRE_TEST_REMOVE_ALL_H */
