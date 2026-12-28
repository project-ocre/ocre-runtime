/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_REMOTE_H
#define OCRED_REMOTE_H

/**
 * @file
 * @brief Clients in the network, for NuttX and Zephyr
 *
 * All of them share one thread, and are ordinary clients for the server.
 */

/**
 * @brief Listen on CONFIG_OCRE_REMOTE_ADDRESS, if there is a key. Otherwise, only print why not.
 *
 * To be called after ocred_server_open().
 *
 * @param path The local socket of the server. Check ocre_platform_local_connect().
 */
void ocred_remote_start(const char *path);

/**
 * @brief Wait until the clients have their answers, and end the thread. To be called after ocred_server_close().
 */
void ocred_remote_stop(void);

#endif /* OCRED_REMOTE_H */
