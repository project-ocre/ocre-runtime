/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_SOCKET_H
#define OCRE_PLATFORM_SOCKET_H

/**
 * @brief Only use one network interface for a socket
 *
 * A server then only gets the connections that arrive there, and a client only connects through it. To be called before
 * bind() and connect().
 *
 * @param fd The socket. It has to be for TCP.
 * @param name The name of the interface
 *
 * @return 0 on success, -ENODEV if there is no interface with this name now, -ENOTSUP if the system cannot do this, or
 * another negative errno value
 */
int ocre_platform_bind_to_interface(int fd, const char *name);

/**
 * @brief Notice when the other side of a connection has disappeared
 *
 * If nothing arrives, the system asks the other side from time to time. If there is no answer, the connection ends with
 * an error. This does nothing if the system cannot do it.
 *
 * @param fd The socket
 * @param idle Ask for the first time after so many seconds without data
 * @param interval Time until it asks again, in seconds
 * @param count The connection ends if so many questions have no answer
 */
void ocre_platform_keep_alive(int fd, int idle, int interval, int count);

#endif /* OCRE_PLATFORM_SOCKET_H */
