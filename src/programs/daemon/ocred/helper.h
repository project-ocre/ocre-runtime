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
 * @brief Serve one client in this process, which was only started for this
 *
 * @param client The socket of the client. It is closed.
 * @param remote It is a TCP connection
 * @param can_wait False to refuse the requests that can take as long as a container runs
 */
void ocred_helper_run(struct local *local, int client, bool remote, bool can_wait, bool verbose);

#endif /* OCRED_HELPER_H */
