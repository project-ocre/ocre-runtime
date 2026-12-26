/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>

#include "helper.h"

/* How long the client can take to send the request, or to receive the response. Then the signal ends the process. */
#define CLIENT_TIMEOUT_S 10

/* How much to tell the client about a failure. The rest is only in the messages of the daemon. */
#define MESSAGES_MAX	 2048

/* Returns an error to be sent to the client. If the client is gone, this does not return. */
static enum ocre_ipc_error receive_request(int client, struct ocre_ipc_request *request, int *fds, size_t *fd_count)
{
	size_t len = 0;
	size_t offset, message_len;

	/* One more byte, to know if there is something after the largest request */

	uint8_t *buffer = malloc(OCRE_IPC_FRAME_MAX + 1);
	if (!buffer) {
		return OCRE_IPC_ERROR_NO_MEMORY;
	}

	for (;;) {
		ssize_t n = ocre_ipc_receive(client, buffer + len, OCRE_IPC_FRAME_MAX + 1 - len, fds, fd_count);
		if (n < 0 && errno == EPROTO) {
			fprintf(stderr, "Got more than %d file descriptors\n", OCRE_IPC_STDIO_COUNT);
			break;
		}

		if (n <= 0) {
			exit(0);
		}

		len += n;

		int complete = ocre_ipc_frame_decode(buffer, len, &offset, &message_len);
		if (complete < 0 || (complete > 0 && len > offset + message_len)) {
			break;
		}

		if (complete > 0) {
			enum ocre_ipc_error error = ocre_ipc_request_decode(buffer + offset, message_len, request);
			free(buffer);
			return error;
		}
	}

	free(buffer);

	return OCRE_IPC_ERROR_MALFORMED;
}

static void send_response(int client, const struct ocre_ipc_response *response)
{
	size_t len;
	uint8_t *frame;

	enum ocre_ipc_error error = ocre_ipc_response_encode(response, &frame, &len);
	if (error) {
		const struct ocre_ipc_response failure = {.command = response->command, .error = error};

		fprintf(stderr, "Failed to encode the response: %s\n", ocre_ipc_strerror(error));

		if (ocre_ipc_response_encode(&failure, &frame, &len)) {
			return;
		}
	}

	/* If this fails, the client is gone */

	ocre_ipc_send(client, frame, len, NULL, 0);

	free(frame);
}

static enum ocre_ipc_error check_request(const struct ocre_ipc_request *request, size_t fd_count, bool can_wait)
{
	const bool start = request->command == OCRE_IPC_CONTAINER_START;
	const bool logs = request->command == OCRE_IPC_CONTAINER_LOGS;

	if ((start || logs || request->command == OCRE_IPC_CONTAINER_ATTACH) && fd_count != OCRE_IPC_STDIO_COUNT) {
		fprintf(stderr, "Expected %d file descriptors, but got %zu\n", OCRE_IPC_STDIO_COUNT, fd_count);
		return OCRE_IPC_ERROR_MALFORMED;
	}

	if ((start || logs || request->command == OCRE_IPC_CONTAINER_WAIT) && !can_wait) {
		fprintf(stderr, "Too many clients are waiting for containers\n");
		return OCRE_IPC_ERROR_FAILED;
	}

	return OCRE_IPC_OK;
}

/* From now on, keep the messages of this process, and of the ones that it starts. Returns where they are, or negative
 * on failure. Then they are not lost, but the client does not get them.
 */
static int hold_messages(int *old_stderr)
{
	int fd = memfd_create("ocre-messages", MFD_CLOEXEC);

	*old_stderr = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 0);

	if (fd >= 0 && *old_stderr >= 0 && dup2(fd, STDERR_FILENO) >= 0) {
		return fd;
	}

	if (fd >= 0) {
		close(fd);
	}

	if (*old_stderr >= 0) {
		close(*old_stderr);
	}

	return -1;
}

/* Write the messages to where they belong. Returns the ones that are interesting if there was a failure. This closes
 * both files.
 */
static char *release_messages(int fd, int old_stderr)
{
	char *line = NULL;
	size_t size = 0;
	size_t len = 0;
	char *messages = calloc(1, MESSAGES_MAX);

	dup2(old_stderr, STDERR_FILENO);
	close(old_stderr);

	FILE *file = fdopen(fd, "r");
	if (!file) {
		/* cppcheck-suppress doubleFree ; if fdopen() fails, it does not close the file descriptor */
		close(fd);
		return messages;
	}

	rewind(file);

	while (getline(&line, &size, file) > 0) {
		const size_t line_len = strlen(line);

		fputs(line, stderr);

		if (messages && strncmp(line, "<inf>", 5) && strncmp(line, "<dbg>", 5) &&
		    len + line_len < MESSAGES_MAX) {
			strcpy(messages + len, line);
			len += line_len;
		}
	}

	free(line);
	fclose(file);

	return messages;
}

/* The client does not see the messages of the daemon. So if a container cannot be created or started, send the reason.
 */
static int call_with_messages(struct local *local, const struct ocre_ipc_request *request, const int *fds,
			      size_t fd_count, int client, struct ocre_ipc_response *response)
{
	int old_stderr;
	int messages = -1;

	if (request->command == OCRE_IPC_CREATE_CONTAINER || request->command == OCRE_IPC_CONTAINER_START) {
		messages = hold_messages(&old_stderr);
	}

	int rc = ocre_local_call(local, request, fds, fd_count, client, response);

	if (messages >= 0) {
		char *string = release_messages(messages, old_stderr);

		if ((rc || response->error || response->result < 0) && string && string[0] && !response->string) {
			response->string = string;
		} else {
			free(string);
		}
	}

	return rc;
}

void ocred_helper_run(struct local *local, int client, bool can_wait, bool verbose)
{
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	struct ocre_ipc_request request = {0};
	struct ocre_ipc_response response = {0};

	alarm(CLIENT_TIMEOUT_S);

	enum ocre_ipc_error error = receive_request(client, &request, fds, &fd_count);
	if (!error) {
		error = check_request(&request, fd_count, can_wait);
	}

	alarm(0);

	if (verbose) {
		fprintf(stderr, "Request: %s (id=%s)\n", ocre_ipc_strcommand(request.command),
			request.id ? request.id : "none");
	}

	if (!error && call_with_messages(local, &request, fds, fd_count, client, &response)) {
		/* Either the client is gone, or the process of the container */

		error = OCRE_IPC_ERROR_FAILED;
	}

	if (error) {
		response.error = error;
	}

	response.command = request.command;

	/* If the container uses the files of the client, it has its own copies */

	for (size_t i = 0; i < fd_count; i++) {
		close(fds[i]);
	}

	if (verbose || response.error) {
		fprintf(stderr, "Response: %s: %s (result=%d)\n", ocre_ipc_strcommand(response.command),
			ocre_ipc_strerror(response.error), response.result);
	}

	alarm(CLIENT_TIMEOUT_S);
	send_response(client, &response);
	alarm(0);

	ocre_ipc_response_clear(&response);
	ocre_ipc_request_clear(&request);
	close(client);
}
