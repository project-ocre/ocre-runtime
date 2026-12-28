/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>

#include "../../common/answer.h"
#include "../../common/bridge.h"
#include "../../common/output.h"
#include "helper.h"
#include "server.h"

/* How long the client can take to send the request, or to receive the answer. Then the signal ends the process. */
#define CLIENT_TIMEOUT_S 10

/* Returns an error if the request is not valid. Then it is the answer. If the client is gone, this does not return. */
static enum ocre_ipc_error receive_request(int client, struct ocre_ipc_message *request, int *fds, size_t *fd_count)
{
	size_t len = 0;

	/* One more byte, to know if there is something after the largest request */

	const size_t size = OCRE_IPC_REQUEST_MAX + 1;

	char *data = malloc(size);
	if (!data) {
		request->error = OCRE_IPC_ERROR_FAILED;
		return request->error;
	}

	do {
		ssize_t n = ocre_platform_local_receive(client, data + len, size - len, fds, fd_count);
		if (n < 0 && errno == EPROTO) {
			free(data);
			request->error = OCRE_IPC_ERROR_MALFORMED;
			ocre_ipc_add(request, "message", "There are too many file descriptors");
			return request->error;
		}

		if (n <= 0) {
			exit(0);
		}

		len += n;
	} while (len < size && !ocre_ipc_find_end(data, len));

	enum ocre_ipc_error error = ocre_ipc_decode(data, len, false, request);

	free(data);

	return error;
}

static void send_answer(int client, const struct ocre_ipc_message *answer)
{
	char *data;
	size_t len;

	if (ocre_ipc_encode(answer, true, &data, &len)) {
		fprintf(stderr, "Failed to allocate memory for the answer\n");
		return;
	}

	/* If this fails, the client is gone */

	ocre_platform_local_send(client, data, len, NULL, 0);

	free(data);
}

/* Tell the user of the daemon what the client gets, with the code and the text of an error */
static void print_answer(const char *request, const struct ocre_ipc_message *answer)
{
	char *data;
	size_t len;
	struct ocre_error error = {0};

	if (ocre_ipc_encode(answer, true, &data, &len)) {
		return;
	}

	ocre_answer_get_error(answer, &error);

	/* The first line has the code */

	fprintf(stderr, "Response: %s: %.*s%s%s\n", request, (int)strcspn(data, "\n"), data, error.code ? ": " : "",
		error.code ? error.text : "");

	ocre_error_clear(&error);
	free(data);
}

/* Returns false if the request cannot be served. Then the answer tells why. */
static bool check_request(const struct ocre_ipc_info *info, size_t fd_count, bool can_wait,
			  struct ocre_ipc_message *answer)
{
	const size_t expected = info->files ? OCRE_IPC_STDIO_COUNT : 0;

	if (fd_count != expected) {
		char message[80];

		snprintf(message, sizeof(message), "Expected %zu file descriptors, but got %zu", expected, fd_count);
		answer->error = OCRE_IPC_ERROR_MALFORMED;
		ocre_ipc_add(answer, "message", message);
		return false;
	}

	if (info->waits && !can_wait) {
		answer->error = OCRE_IPC_ERROR_BUSY;
		ocre_ipc_add(answer, "message", "Too many requests are waiting for containers");
		return false;
	}

	return true;
}

/* The other end of this connection is in the process of the helper */
static int connect_helper(void *arg)
{
	return *(int *)arg;
}

static int open_pipe(void *arg, int ends[2], bool terminal)
{
	(void)arg;

	/* The output is delayed without a terminal, but it is better than nothing */

	return terminal && !ocre_output_open_terminal(ends, true) ? 0 : pipe2(ends, O_CLOEXEC);
}

static void run_bridge(int client, int helper, const struct ocre_ipc_message *request)
{
	bool active = true;
	const struct ocre_bridge_ops ops = {connect_helper, open_pipe, &helper};
	struct ocre_bridge *bridge = ocre_bridge_create(&ops, client, request, ocred_server_now());

	while (bridge && active) {
		struct pollfd pfds[OCRE_BRIDGE_PFDS];
		struct timespec timeout = {0};
		const int64_t deadline = ocre_bridge_get_events(bridge, pfds);
		const int64_t now = ocred_server_now();

		if (deadline > now) {
			timeout.tv_sec = (deadline - now) / 1000;
			timeout.tv_nsec = (deadline - now) % 1000 * 1000000;
		}

		if (ppoll(pfds, OCRE_BRIDGE_PFDS, deadline == INT64_MAX ? NULL : &timeout, NULL) < 0) {
			if (errno != EINTR) {
				perror("ppoll");
				break;
			}

			continue;
		}

		active = ocre_bridge_handle(bridge, pfds, ocred_server_now());
	}

	if (bridge) {
		ocre_bridge_destroy(bridge);
	}
}

/* The streams are in the connection of the client. So let another process copy them, and send the request to us with
 * files, as any other client. Returns our new client, or negative on failure.
 */
static int start_bridge(int client, const struct ocre_ipc_message *request)
{
	int ends[2];

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends)) {
		perror("socketpair");
		return -1;
	}

	fflush(NULL);

	const pid_t pid = fork();

	if (pid < 0) {
		perror("fork");
		close(ends[0]);
		close(ends[1]);
		return -1;
	}

	if (!pid) {
		close(ends[0]);
		run_bridge(client, ends[1], request);
		exit(0);
	}

	close(ends[1]);

	return ends[0];
}

/* Replace the client by its bridge if the request needs one. Returns an error if this is not possible. */
static enum ocre_ipc_error use_bridge(int *client, struct ocre_ipc_message *request, int *fds, size_t *fd_count)
{
	if (!ocre_ipc_get(request, "streams")) {
		return OCRE_IPC_OK;
	}

	if (*fd_count) {
		ocre_ipc_clear(request);
		request->error = OCRE_IPC_ERROR_MALFORMED;
		ocre_ipc_add(request, "message", "There are files, but the streams are in the connection");
		return request->error;
	}

	const int bridge = start_bridge(*client, request);

	ocre_ipc_clear(request);

	if (bridge < 0) {
		request->error = OCRE_IPC_ERROR_FAILED;
		ocre_ipc_add(request, "message", "Failed to start a process for the streams");
		return request->error;
	}

	close(*client);
	*client = bridge;

	return receive_request(*client, request, fds, fd_count);
}

void ocred_helper_run(struct local *local, int client, bool can_wait, bool verbose)
{
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	struct ocre_ipc_message request = {0};
	struct ocre_ipc_message answer = {0};

	alarm(CLIENT_TIMEOUT_S);
	enum ocre_ipc_error error = receive_request(client, &request, fds, &fd_count);
	error = error ? error : use_bridge(&client, &request, fds, &fd_count);
	alarm(0);

	const char *name = ocre_ipc_get_info(request.request)->name;

	if (verbose) {
		const char *id = ocre_ipc_get(&request, "id");

		fprintf(stderr, "Request: %s (id=%s)\n", name, id ? id : "none");
	}

	if (!error && check_request(ocre_ipc_get_info(request.request), fd_count, can_wait, &answer)) {
		ocre_local_call(local, &request, fd_count ? fds : NULL, client, NULL, &answer);
	}

	/* If the container uses the files of the client, it has its own copies */

	for (size_t i = 0; i < fd_count; i++) {
		close(fds[i]);
	}

	if (verbose) {
		print_answer(name, error ? &request : &answer);
	}

	alarm(CLIENT_TIMEOUT_S);
	send_answer(client, error ? &request : &answer);
	alarm(0);

	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);
	close(client);
}
