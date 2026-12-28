/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_EXECUTE_H
#define OCRED_EXECUTE_H

#include <stdbool.h>

#include <ocre/ocre.h>
#include <ocre/ipc/protocol.h>

/**
 * @file
 * @brief Executes the requests with the Ocre Library, for a daemon that runs the containers itself
 *
 * On Linux, the containers have their own processes, so local.h does this there.
 */

/** What a request needs, besides the message */
struct ocred_execution {
	struct ocre_context *context; /**< Where the containers are. All the requests can use the same one. */

	const int *fds; /**< The standard streams of the client, if the request needs them */

	/** Where "attach" reads what the user types. For the other requests, there is never something to read. As in
	 * ocre_container_attach() and ocre_container_wait(), it must not block, and fails if the user is gone. This
	 * also ends "wait", "logs", and "start" with the field "keep". Then nobody gets the answer, so it means
	 * nothing.
	 */
	int input;

	/**
	 * @brief Tell who waits for a container that is not detached
	 *
	 * This is called just before the container starts, and with NULL after the wait has ended. If the user is gone
	 * in the meantime, the container has to be killed, but not if keep is true. It stays valid until the second
	 * call returns.
	 */
	void (*set_foreground)(void *arg, struct ocre_container *container, bool keep);
	void *arg; /**< For set_foreground() */
};

/**
 * @brief Execute a request
 *
 * This takes as long as the request needs. Any number of threads can do it at the same time.
 *
 * @param[out] answer The answer. Should be cleared with ocre_ipc_clear(). If the request has failed, it has the reason,
 * and nothing is written for the user.
 */
void ocred_execute(const struct ocred_execution *execution, const struct ocre_ipc_message *request,
		   struct ocre_ipc_message *answer);

#endif /* OCRED_EXECUTE_H */
