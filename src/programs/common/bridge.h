/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_BRIDGE_H
#define OCRE_BRIDGE_H

#include <poll.h>
#include <stdbool.h>
#include <stdint.h>

#include <ocre/ipc/channel.h>

/**
 * @file
 * @brief A client that cannot send its files, because the streams are in its connection
 *
 * For the server, the bridge is a local client: it sends the request of the actual client, with files that it has
 * created. If the actual client is gone, the bridge closes the local connection, so the server does the same as for any
 * other client. Nothing here waits, so one thread can have several bridges.
 *
 * The client can send one request after the other. Between two of them, the bridge is idle.
 */

/** How many file descriptors to wait for: the channel, and the local connection */
#define OCRE_BRIDGE_PFDS (OCRE_IPC_CHANNEL_PFDS + 1)

/** What a bridge needs from the program that runs it */
struct ocre_bridge_ops {
	/** Connect to the server. Returns negative on failure. The connection then belongs to the bridge. */
	int (*connect)(void *arg);

	/** Tell if the client still has a valid key. This is for each request after the first one. Can be NULL. */
	bool (*is_allowed)(void *arg);

	/** True if the server also serves one request after the other. If not, each one gets its own connection. */
	bool keeps_server;

	/** Create a pipe. The first end is for reading. The terminal is only a wish: the server then writes each line
	 * at once. Returns 0 on success.
	 */
	int (*open_pipe)(void *arg, int ends[2], bool terminal);

	/** The key of the client was checked. Can be NULL. */
	void (*checked)(void *arg, enum ocre_platform_tls_status status);

	void *arg; /**< For these functions */
};

/** A client, and its connection to the server */
struct ocre_bridge;

/**
 * @brief Serve a client
 *
 * @param ops They must be valid until ocre_bridge_destroy()
 * @param socket The connection to the client. On success, it belongs to the bridge.
 * @param tls Its encryption, or NULL. It always belongs to the bridge.
 * @param request The request, if it was already received. Then the bridge only serves this one. Otherwise NULL.
 * @param now The time in milliseconds. It never goes back.
 *
 * @return The bridge, or NULL if there is no memory
 */
struct ocre_bridge *ocre_bridge_create(const struct ocre_bridge_ops *ops, int socket, struct ocre_platform_tls *tls,
				       const struct ocre_ipc_message *request, int64_t now);

/**
 * @brief Get what to wait for before ocre_bridge_handle()
 *
 * @param now The time in milliseconds
 *
 * @return Do not wait longer than this. INT64_MAX to wait forever.
 */
int64_t ocre_bridge_get_events(struct ocre_bridge *bridge, struct pollfd pfds[OCRE_BRIDGE_PFDS], int64_t now);

/**
 * @brief Do what is possible now
 *
 * @return False when the client has everything, or is gone
 */
bool ocre_bridge_handle(struct ocre_bridge *bridge, const struct pollfd pfds[OCRE_BRIDGE_PFDS], int64_t now);

/**
 * @brief Tell since when the bridge is idle
 *
 * @return The time in milliseconds. INT64_MAX if there is a request, or if there was none yet.
 */
int64_t ocre_bridge_get_idle_since(const struct ocre_bridge *bridge);

/**
 * @brief Do not take another request from the client. It gets the answer that it still waits for.
 *
 * @param now The time in milliseconds
 *
 * @return False if there was no request yet. Then the bridge can be destroyed.
 */
bool ocre_bridge_end(struct ocre_bridge *bridge, int64_t now);

/**
 * @brief Close the connections and the files, and free the memory
 */
void ocre_bridge_destroy(struct ocre_bridge *bridge);

#endif /* OCRE_BRIDGE_H */
