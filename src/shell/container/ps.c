/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>

#include <ocre/ocre.h>

#include "../command.h"

static const char *container_statuses[] = {"UNKNOWN", //
					   "CREATED", //
					   "RUNNING", //
					   "PAUSED ", //
					   "EXITED ", //
					   "STOPPED", //
					   "ERROR  "};

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s container ps [CONTAINER]\n", session->name);
	ocre_shell_message(session, "\nList containers in Ocre context.\n");
	return -1;
}

static void header(const struct ocre_shell_session *session)
{
	ocre_shell_print(session, "ID\tSTATUS\tIMAGE\n");
}

static int list_container(const struct ocre_shell_session *session, struct ocre_container *container)
{
	const char *id = ocre_container_get_id(container);
	const char *image = ocre_container_get_image(container);
	ocre_container_status_t status = ocre_container_get_status(container);

	if (!id || !image || status == OCRE_CONTAINER_STATUS_UNKNOWN) {
		return -1;
	}

	ocre_shell_print(session, "%s\t%s\t%s\n", id, container_statuses[status], image);

	return 0;
}

static int list_containers(const struct ocre_shell_session *session)
{
	int ret = -1;
	int num_failed = 0;
	int num_containers = ocre_context_get_container_count(session->context);
	if (num_containers < 0) {
		ocre_shell_message(session, "Failed to get number of containers\n");
		return -1;
	}

	if (num_containers == 0) {
		return 0;
	}

	struct ocre_container **containers = malloc(sizeof(struct ocre_container *) * num_containers);
	if (!containers) {
		ocre_shell_message(session, "Failed to allocate memory for containers\n");
		return -1;
	}

	num_containers = ocre_context_get_containers(session->context, containers, num_containers);
	if (num_containers < 0) {
		ocre_shell_message(session, "Failed to list containers\n");
		goto finish;
	}

	for (int i = 0; i < num_containers; i++) {
		if (ocre_context_hold_container(session->context, containers[i])) {
			/* It was removed in the meantime. This is not an error. */

			continue;
		}

		if (list_container(session, containers[i])) {
			/* It can also be removed now, by itself or by somebody else. There can already be another one
			 * with this ID.
			 */

			const char *id = ocre_container_get_id(containers[i]);
			struct ocre_container *container = id ? ocre_shell_get_container(session, id) : NULL;

			if (container && list_container(session, container)) {
				ocre_shell_message(session, "Failed to list container %d\n", i);
				num_failed++;
			}
		}

		ocre_container_release(containers[i]);
	}

	ret = num_failed ? -1 : 0;

finish:
	free(containers);
	return ret;
}

int ocre_shell_cmd_container_ps(const struct ocre_shell_session *session, int argc, char **argv)
{
	switch (argc) {
		case 1: {
			header(session);
			return list_containers(session);
		}
		case 2: {
			struct ocre_container *container = ocre_shell_get_container(session, argv[1]);
			if (!container) {
				ocre_shell_message(session, "Failed to get container '%s'\n", argv[1]);
				return -1;
			}

			header(session);

			if (list_container(session, container)) {
				ocre_shell_message(session, "Failed to list container '%s'\n", argv[1]);
				return -1;
			}

			return 0;
		}
		default:
			ocre_shell_message(session, "'%s container ps' requires at most one argument\n\n",
					   session->name);
			return usage(session);
	}
}
