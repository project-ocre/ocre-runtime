/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ipc/key.h>
#include <ocre/ipc/tcp.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/process_name.h>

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

		if (n < 0 && errno == EMFILE) {
			free(data);
			request->error = OCRE_IPC_ERROR_FAILED;
			ocre_ipc_add(request, "message", strerror(EMFILE));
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

/* What the process of the bridge knows */
struct bridge_process {
	int client;
	int helper; /* The connection to the process of the helper */
	const char *key_file;
	bool remote;
	bool verbose;
	char name[OCRE_PLATFORM_TLS_NAME_MAX + 1]; /* What the client says that its name is */
	char address[80];
};

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int connect_helper(void *arg)
{
	/* The request is here. From now on, the client gets its answer, also if the daemon ends. */

	signal(SIGTERM, SIG_IGN);

	return ((const struct bridge_process *)arg)->helper;
}

static int open_pipe(void *arg, int ends[2], bool terminal)
{
	(void)arg;

	/* The output is delayed without a terminal, but it is better than nothing */

	return terminal && !ocre_output_open_terminal(ends, true) ? 0 : pipe2(ends, O_CLOEXEC);
}

/* The file is read each time. So a key that was removed does not work anymore, without a restart of the daemon. */
static int find_key(void *arg, const char *name, struct ocre_platform_tls_key *key)
{
	struct ocre_error error = {0};
	struct bridge_process *process = arg;

	snprintf(process->name, sizeof(process->name), "%s", name);

	const int rc = ocre_ipc_key_read(process->key_file, name, key, &error);

	if (rc < 0) {
		fprintf(stderr, "%s\n", error.text);
		ocre_error_clear(&error);
	}

	return rc;
}

/* The client could be gone before we want to know this */
static void get_address(struct bridge_process *process)
{
	char host[64] = "?";
	char port[8] = "?";
	struct sockaddr_storage address;
	socklen_t len = sizeof(address);

	if (!getpeername(process->client, (struct sockaddr *)&address, &len)) {
		getnameinfo((const struct sockaddr *)&address, len, host, sizeof(host), port, sizeof(port),
			    NI_NUMERICHOST | NI_NUMERICSERV);
	}

	snprintf(process->address, sizeof(process->address), "%s, port %s", host, port);
	ocre_platform_set_process_name("ocred-remote", "ocred: remote %s", host);
}

static void print_client(void *arg, enum ocre_platform_tls_status status)
{
	const struct bridge_process *process = arg;

	if (status != OCRE_PLATFORM_TLS_READY) {
		/* Not its name: without the right key, it can be anything */

		fprintf(stderr, "Refused a client from %s: %s\n", process->address,
			status == OCRE_PLATFORM_TLS_REFUSED  ? "it has no valid key"
			: status == OCRE_PLATFORM_TLS_NO_TLS ? "it does not use a key"
							     : "it did not finish the encryption");
	} else if (process->verbose) {
		fprintf(stderr, "Client '%s' connected from %s\n", process->name, process->address);
	}
}

static void run_bridge(struct bridge_process *process, const struct ocre_ipc_message *request)
{
	bool active = true;
	struct ocre_platform_tls *tls = NULL;
	const struct ocre_bridge_ops ops = {connect_helper, open_pipe, print_client, process};

	if (process->remote) {
		get_address(process);
	}

	if (process->key_file) {
		tls = ocre_platform_tls_open(process->client, NULL, find_key, process);

		if (!tls) {
			fprintf(stderr, "Failed to prepare the encryption\n");
			return;
		}
	}

	struct ocre_bridge *bridge = ocre_bridge_create(&ops, process->client, tls, request, ocred_server_now());

	while (bridge && active) {
		struct pollfd pfds[OCRE_BRIDGE_PFDS];
		struct timespec timeout = {0};
		const int64_t now = ocred_server_now();
		const int64_t deadline = ocre_bridge_get_events(bridge, pfds, now);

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

/* The client cannot send files. So let another process copy its streams, and send the request to us with files, as any
 * other client. The request is NULL if it was not received yet. Returns our new client, or negative on failure.
 */
static int start_bridge(struct bridge_process *process, const struct ocre_ipc_message *request, pid_t *bridge)
{
	int ends[2];

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends)) {
		perror("socketpair");
		return -1;
	}

	fflush(NULL);

	*bridge = fork();

	if (*bridge < 0) {
		perror("fork");
		close(ends[0]);
		close(ends[1]);
		return -1;
	}

	if (!*bridge) {
		close(ends[0]);
		process->helper = ends[1];
		run_bridge(process, request);
		exit(0);
	}

	close(ends[1]);

	return ends[0];
}

/* Replace the client by its bridge if the request needs one. Returns an error if this is not possible. */
static enum ocre_ipc_error use_bridge(int *client, struct ocre_ipc_message *request, int *fds, size_t *fd_count,
				      pid_t *pid)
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

	struct bridge_process process = {.client = *client};
	const int bridge = start_bridge(&process, request, pid);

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

void ocred_helper_run(struct local *local, const struct ocred_client *info, bool verbose)
{
	int client = info->socket;
	pid_t bridge = 0;
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	struct ocre_ipc_message request = {0};
	struct ocre_ipc_message answer = {0};

	ocre_platform_set_process_name("ocred-request", "ocred: request");

	if (info->remote) {
		struct bridge_process process = {
			.client = client, .key_file = info->key_file, .remote = true, .verbose = verbose};

		ocre_ipc_tcp_prepare(client);

		const int local_client = start_bridge(&process, NULL, &bridge);

		close(client);

		if (local_client < 0) {
			return;
		}

		client = local_client;
	}

	/* A bridge has its own limits, and is gone if the client is too slow */

	alarm(info->remote ? 0 : CLIENT_TIMEOUT_S);

	enum ocre_ipc_error error = receive_request(client, &request, fds, &fd_count);

	if (!error && !info->remote) {
		error = use_bridge(&client, &request, fds, &fd_count, &bridge);
	}

	alarm(0);

	/* From now on, the client gets its answer, also if the daemon ends */

	signal(SIGTERM, SIG_IGN);

	const char *name = ocre_ipc_get_info(request.request)->name;
	const char *id = ocre_ipc_get(&request, "id");

	/* With a new line in it, a client could write other lines into the log */

	id = id && !ocre_is_valid_name(id) ? "?" : id;

	ocre_platform_set_process_name("ocred-request", "ocred: request %s%s%s", name, id ? " " : "", id ? id : "");

	if (verbose) {
		fprintf(stderr, "Request: %s (id=%s)\n", name, id ? id : "none");
	}

	if (!error && check_request(ocre_ipc_get_info(request.request), fd_count, info->can_wait, &answer)) {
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

	/* The place of this client is only free after it has the answer */

	if (bridge > 0) {
		waitpid(bridge, NULL, 0);
	}
}
