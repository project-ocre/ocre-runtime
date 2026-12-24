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
#include <ocre/ipc/protocol.h>

#include "../../../ocre/container_config.h"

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

	/** Called when the container exits, or if it does not start, before anybody is told. Only for a process with a
	 * single container. NULL for the daemon.
	 */
	void (*exited)(int start_result, int exit_status);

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
int ocred_server_listen(struct server *server, const char *path);

/**
 * @brief Open /dev/null as the standard streams that are closed
 *
 * @return 0 on success
 */
int ocred_server_reserve_stdio(void);

/**
 * @brief Handle SIGTERM and SIGINT, and ignore the ones that the clients can cause
 */
void ocred_server_setup_signals(void);

/**
 * @brief Add a client that is already connected
 *
 * @return 0 on success. Then the socket belongs to the server.
 */
int ocred_server_add_client(struct server *server, int socket);

/**
 * @brief Serve the clients until a stop is requested, or until there is nobody to start the single container
 */
void ocred_server_run(struct server *server);

/**
 * @brief After ocred_server_run(), serve the clients that are already connected. Do not wait long for the ones that are
 * stuck.
 */
void ocred_server_drain(struct server *server);

/**
 * @brief Disconnect all the clients
 */
void ocred_server_close(struct server *server);

/**
 * @brief Request ocred_server_run() to return. Can be called from a signal handler.
 */
void ocred_server_stop(void);

/**
 * @brief Send the response to a client
 */
void ocred_server_respond(struct server *server, struct client *client, const struct ocre_ipc_response *response);

/**
 * @brief Send a response with no strings to a client
 */
void ocred_server_respond_result(struct server *server, struct client *client, uint32_t command, uint32_t error,
				 int32_t result);

/* handlers.c */

/**
 * @brief Process the request
 *
 * On return, the client is either waiting for a container, or has a response to be sent.
 */
void ocred_handle_request(struct server *server, struct client *client, const struct ocre_ipc_request *request);

/* containers.c */

/**
 * @brief Create a container
 */
struct container *ocred_container_create(struct server *server, const struct ocre_ipc_request *request);

/**
 * @brief Load a container that is already in the context
 */
struct container *ocred_container_load(struct server *server, const char *id,
				       const struct ocre_container_config *config);

/**
 * @brief Get the settings of the container from the request that creates it
 *
 * @return The settings. They have the pointers of the request, so do not free them.
 */
struct ocre_container_config ocred_get_config(const struct ocre_ipc_request *request);

/**
 * @brief Get a container by its ID
 */
struct container *ocred_container_find(struct server *server, const char *id);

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
int ocred_container_start(struct server *server, struct container *container, const int *fds,
			  const bool *explicit_stdio);

/**
 * @brief Remove a container that is not running
 */
int ocred_container_remove(struct server *server, struct container *container);

/**
 * @brief Handle containers that started or exited
 */
void ocred_containers_process_events(struct server *server);

/**
 * @brief Try to kill the containers that should not be running anymore
 *
 * @return True if there are still containers to be killed, so this should be called again
 */
bool ocred_containers_kill_pending(struct server *server);

/**
 * @brief Request that all the containers are killed
 */
void ocred_containers_kill_all(struct server *server);

/**
 * @brief Check if there is any container running
 */
bool ocred_containers_running(const struct server *server);

#endif /* OCRED_SERVER_H */
