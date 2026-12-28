/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_HELPER_H
#define OCRED_HELPER_H

#include <stdbool.h>

#include "../../common/local.h"

/** A client that has connected, and what it can do */
struct ocred_client {
	int socket;
	bool remote;	      /**< It is a TCP connection */
	const char *key_file; /**< The keys for these. NULL if they need none. */
	bool can_wait;	      /**< False to refuse the requests that can take as long as a container runs */
};

/**
 * @brief Serve one client in this process, which was only started for this
 *
 * @param client The client. Its socket is closed.
 */
void ocred_helper_run(struct local *local, const struct ocred_client *client, bool verbose);

#endif /* OCRED_HELPER_H */
