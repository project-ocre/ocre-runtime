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

/**
 * @brief Serve one request in this process, which was only started for this
 *
 * @param client The connection to the client, which has begun to send the request. It is closed here, but the daemon
 * has another file descriptor for it.
 * @param can_wait False to refuse the requests that can take as long as a container runs
 *
 * @return True if the client can send another request on the same connection
 */
bool ocred_helper_run(struct local *local, int client, bool can_wait, bool verbose);

/**
 * @brief Serve a client in the network in this process, which was only started for this
 *
 * For the daemon, this process is a local client, which sends the requests of the actual one. After SIGTERM, it ends as
 * soon as there is no request.
 *
 * @param client The TCP connection. It is closed.
 * @param server The connection to the daemon. It is closed.
 * @param key_file The keys for the clients in the network. NULL if they need none.
 */
void ocred_remote_run(int client, int server, const char *key_file, bool verbose);

#endif /* OCRED_HELPER_H */
