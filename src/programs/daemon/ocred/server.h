/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRED_SERVER_H
#define OCRED_SERVER_H

#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ocre/ocre.h>
#include <ocre/output.h>
#include <ocre/ipc/protocol.h>

/*
 * The daemon has one main thread, which handles all the clients in a poll() loop and never blocks on a container.
 *
 * Each running container has one monitor thread, that starts it and waits for it to exit. The monitor thread does not
 * touch any of the structures below, except for the fields of struct container which are protected by the mutex. It
 * then wakes up the main thread.
 */

enum client_state {
	CLIENT_RECEIVING,  /**< Did not receive the full request yet */
	CLIENT_WAIT_START, /**< Waiting for the container to start or, if it is not detached, to exit */
	CLIENT_WAIT_EXIT,  /**< Waiting for the container to exit */
	CLIENT_SENDING,	   /**< Sending the response */
	CLIENT_CLOSED,	   /**< To be freed */
};

struct client {
	int socket;
	enum client_state state;
	int64_t deadline; /**< When to give up on receiving the request or on sending the response */

	/* Request */
	uint8_t *rx;
	size_t rx_len;
	int fds[OCRE_IPC_STDIO_COUNT]; /**< File descriptors received from the client */
	size_t fd_count;

	/* Response */
	uint8_t *tx;
	size_t tx_len;
	size_t tx_sent;

	struct container *container; /**< Which container the client is waiting for */

	struct client *next;
};

struct container_event {
	bool started;
	bool exited;
	int start_result;
	int exit_status;
};

struct container {
	struct ocre_container *handle;

	/** The file descriptors used by the container. They are valid for the whole life of the container, but refer to
	 * /dev/null while it is not running.
	 */
	int stdio[OCRE_IPC_STDIO_COUNT];

	bool running;	  /**< The monitor thread exists */
	bool auto_remove; /**< Remove it when it exits, or if it fails to start */
	bool must_kill;	  /**< It should not be running anymore. Keep trying to kill it until it exits. */
	pthread_t monitor;
	struct server *server;

	/** Reported by the monitor thread. Protected by the server mutex. */
	struct container_event event;

	char *dir; /**< Directory of the log */

	/** Copies the output to the log. NULL if not running. Protected by the server mutex. */
	struct ocre_output *output;

	struct container *next;
};

struct server {
	struct ocre_context *context;
	bool verbose;
	const sigset_t *wait_mask; /**< Signals blocked while waiting. NULL to not change them. */

	int listener;
	int64_t accept_after; /**< Do not accept new clients before this */
	struct client *clients;
	struct pollfd *pfds;
	size_t pfds_size;

	struct container *containers;
	pthread_mutex_t mutex;
	int wake[2]; /**< Pipe to wake up the main thread */
};

/* server.c */

/**
 * @brief Create the control socket
 *
 * Fails if there is already another daemon using it.
 */
int server_listen(struct server *server, const char *path);

/**
 * @brief Serve the clients until a stop is requested
 */
void server_run(struct server *server);

/**
 * @brief Request server_run() to return. Can be called from a signal handler.
 */
void server_stop(void);

/**
 * @brief Send the response to a client
 */
void server_respond(struct server *server, struct client *client, const struct ocre_ipc_response *response);

/**
 * @brief Send a response with no strings to a client
 */
void server_respond_result(struct server *server, struct client *client, uint32_t command, uint32_t error,
			   int32_t result);

/* handlers.c */

/**
 * @brief Process the request
 *
 * On return, the client is either waiting for a container, or has a response to be sent.
 */
void handle_request(struct server *server, struct client *client, const struct ocre_ipc_request *request);

/* containers.c */

/**
 * @brief Create a container
 */
struct container *container_create(struct server *server, const struct ocre_ipc_request *request);

/**
 * @brief Get a container by its ID
 */
struct container *container_find(struct server *server, const char *id);

/**
 * @brief Start a container
 *
 * @param server The server
 * @param container The container
 * @param fds The file descriptors of the client. The caller still owns them.
 * @param explicit_stdio Which file descriptors were explicitly set by the user
 *
 * @return 0 if the container is starting, negative on failure
 */
int container_start(struct server *server, struct container *container, const int *fds, const bool *explicit_stdio);

/**
 * @brief Do not wait anymore for who receives the output of a container that should exit
 */
void container_abandon_output(struct container *container);

/**
 * @brief Remove a container that is not running
 */
int container_remove(struct server *server, struct container *container);

/**
 * @brief Handle containers that started or exited
 */
void containers_process_events(struct server *server);

/**
 * @brief Try to kill the containers that should not be running anymore
 *
 * @return True if there are still containers to be killed, so this should be called again
 */
bool containers_kill_pending(struct server *server);

/**
 * @brief Request that all the containers are killed
 */
void containers_kill_all(struct server *server);

/**
 * @brief Check if there is any container running
 */
bool containers_running(const struct server *server);

#endif /* OCRED_SERVER_H */
