/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_SERVER_H
#define OCRED_SERVER_H

#include <pthread.h>

#include <ocre/ocre.h>

/**
 * @file
 * @brief The server that runs the containers in the same program, for NuttX and Zephyr
 *
 * There can only be one at a time.
 */

/**
 * @brief Begin to listen. From now on, the clients can connect, but they get no answer before ocred_server_run().
 *
 * @param path Where the clients find it. Check ocre_platform_local_listen().
 *
 * @return 0 on success, negative on failure. In this case errno is set. It is EADDRINUSE if there already is a server.
 */
int ocred_server_open(const char *path);

/**
 * @brief Serve the clients, until ocred_server_stop()
 *
 * It also starts the containers that were running before, after CONFIG_OCRE_START_DELAY.
 */
void ocred_server_run(struct ocre_context *context);

/**
 * @brief End ocred_server_run(). A signal handler can call this.
 */
void ocred_server_stop(void);

/**
 * @brief After ocred_server_run(), stop the containers and wait for the requests
 *
 * The containers can finish their work, and start again the next time. The clients get the answers.
 */
void ocred_server_finish(void);

/**
 * @brief Do not listen anymore. Call it after ocred_server_finish().
 */
void ocred_server_close(void);

/**
 * @brief Create the thread of a request. Each program has its own implementation, because of the stack and the signals.
 *
 * @return 0 on success
 */
int ocred_create_thread(pthread_t *thread, void *(*run)(void *arg), void *arg);

/**
 * @brief Interrupt a write() of a thread, because nobody reads what it writes anymore
 *
 * Each system has its own one. It does nothing where such a write() returns by itself. The thread can also be somewhere
 * else, so call it again until the thread has finished.
 */
void ocred_interrupt_thread(pthread_t thread);

#endif /* OCRED_SERVER_H */
