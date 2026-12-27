/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_ANSWER_H
#define OCRE_ANSWER_H

#include <stdbool.h>
#include <stdio.h>

#include <ocre/ocre.h>
#include <ocre/ipc/protocol.h>

/* What who runs the containers writes in more than one place. The client reads it. */

static inline const char *ocre_answer_status_name(ocre_container_status_t status)
{
	static const char *const names[] = {
		[OCRE_CONTAINER_STATUS_UNKNOWN] = "error",   [OCRE_CONTAINER_STATUS_CREATED] = "created",
		[OCRE_CONTAINER_STATUS_RUNNING] = "running", [OCRE_CONTAINER_STATUS_PAUSED] = "paused",
		[OCRE_CONTAINER_STATUS_EXITED] = "exited",   [OCRE_CONTAINER_STATUS_STOPPED] = "stopped",
		[OCRE_CONTAINER_STATUS_ERROR] = "error",
	};

	return names[status];
}

/* The status of a container that does not run */
static inline ocre_container_status_t ocre_answer_get_status(bool started, bool stopped)
{
	if (!started) {
		return OCRE_CONTAINER_STATUS_CREATED;
	}

	return stopped ? OCRE_CONTAINER_STATUS_STOPPED : OCRE_CONTAINER_STATUS_EXITED;
}

static inline void ocre_answer_add_container(struct ocre_ipc_message *answer, const char *id, const char *image,
					     ocre_container_status_t status, bool detached)
{
	ocre_ipc_add(answer, "id", id);
	ocre_ipc_add(answer, "image", image);
	ocre_ipc_add(answer, "status", ocre_answer_status_name(status));
	ocre_ipc_add(answer, "detached", detached ? "1" : NULL);
}

static inline void ocre_answer_add_exit_status(struct ocre_ipc_message *answer, int exit_status)
{
	char number[16];
	const bool killed = OCRE_WIFSIGNALED(exit_status);

	snprintf(number, sizeof(number), "%d", killed ? OCRE_WTERMSIG(exit_status) : OCRE_WEXITSTATUS(exit_status));
	ocre_ipc_add(answer, killed ? "signal" : "exit_code", number);
}

#endif /* OCRE_ANSWER_H */
