/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_SERVER_H
#define OCRED_SERVER_H

#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include <ocre/ipc/protocol.h>

/**
 * @file
 * @brief Server of a control socket
 *
 * Everything happens in the thread that calls ocred_server_process(), and nothing there blocks. Each client sends one
 * request, and gets one answer, which can come later.
 */

/** What happens with a client now */
enum client_state {
	CLIENT_RECEIVING, /**< Did not receive the full request yet */
	CLIENT_WAITING,	  /**< Waiting for something to happen before we answer */
	CLIENT_SENDING,	  /**< Sending the answer */
	CLIENT_CLOSED,	  /**< To be freed */
};

/** A client that is connected. It is freed after its answer was sent. */
struct client {
	int socket;
	enum client_state state;
	int64_t deadline; /**< When to give up on receiving the request or on sending the answer */

	/* Request */
	char *rx;		       /**< What was received until now */
	size_t rx_len;		       /**< How many bytes these are */
	int fds[OCRE_IPC_STDIO_COUNT]; /**< File descriptors received from the client */
	size_t fd_count;
	enum ocre_ipc_request request; /**< Set when the full request is there */
	int64_t end_time; /**< When the supervisor kills the container, or gives up on it. Only while this waits for its
			     end. */

	/* Answer */
	char *tx;	/**< The encoded answer */
	size_t tx_len;	/**< How many bytes the answer has */
	size_t tx_sent; /**< How many of them were already sent */

	struct client *next;
};

/** A server, and its clients. Set wait_mask and the functions, a listener of -1, and the rest to zero. */
struct server {
	const sigset_t *wait_mask; /**< Signals blocked while waiting. NULL to not change them. */

	/**
	 * Called for each valid request. It either answers, or changes the state to CLIENT_WAITING. If the request
	 * needs the file descriptors, all of them are there. They are closed after it returns.
	 */
	void (*request)(struct client *client, const struct ocre_ipc_message *request);

	/** Called when a client in the state CLIENT_WAITING is gone */
	void (*disconnected)(const struct client *client);

	int listener;	      /**< The control socket. Negative if there is none. */
	int64_t accept_after; /**< Do not accept new clients before this */
	struct client *clients;
	struct pollfd *pfds; /**< Memory for poll(), which is used again each time */
	size_t pfds_size;    /**< For how many file descriptors there is room */
};

/**
 * @brief Create the control socket
 *
 * Fails if there is already another process using it.
 *
 * @param group The members of this group can also connect. (gid_t)-1 for only our own user.
 */
int ocred_server_listen(struct server *server, const char *path, gid_t group);

/**
 * @brief Open /dev/null as the standard streams that are closed
 *
 * @return 0 on success
 */
int ocred_server_reserve_stdio(void);

/**
 * @brief Get the time for the deadlines, in milliseconds
 */
int64_t ocred_server_now(void);

/**
 * @brief Add a client that is already connected
 *
 * @return 0 on success. Then the socket belongs to the server.
 */
int ocred_server_add_client(struct server *server, int socket);

/**
 * @brief Wait until something happens, and serve the clients
 *
 * @param others Other file descriptors to wait for
 * @param other_count How many of them
 * @param deadline Do not wait longer than this. INT64_MAX to wait forever. A signal also ends the wait.
 */
void ocred_server_process(struct server *server, const struct pollfd *others, size_t other_count, int64_t deadline);

/**
 * @brief Serve the clients that are already connected. Do not wait long for the ones that are stuck.
 */
void ocred_server_drain(struct server *server);

/**
 * @brief Send the answer to a client
 */
void ocred_server_respond(struct client *client, const struct ocre_ipc_message *answer);

#endif /* OCRED_SERVER_H */
