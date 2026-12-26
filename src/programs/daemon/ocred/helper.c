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

/* How long the client can take to send the request, or to receive the answer. Then the signal ends the process. */
#define CLIENT_TIMEOUT_S 10

/* How much to tell the client about a failure. The rest is only in the messages of the daemon. */
#define MESSAGES_MAX	 2048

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
		ssize_t n = ocre_ipc_receive(client, data + len, size - len, fds, fd_count);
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

static void send_answer(int client, const char *request, const struct ocre_ipc_message *answer, bool verbose)
{
	char *data;
	size_t len;

	if (ocre_ipc_encode(answer, true, &data, &len)) {
		fprintf(stderr, "Failed to allocate memory for the answer\n");
		return;
	}

	if (verbose || answer->error) {
		/* The first line has the reason. The messages are already there. */

		fprintf(stderr, "Response: %s: %.*s\n", request, (int)strcspn(data, "\n"), data);
	}

	/* If this fails, the client is gone */

	ocre_ipc_send(client, data, len, NULL, 0);

	free(data);
}

static enum ocre_ipc_error check_request(const struct ocre_ipc_info *info, size_t fd_count, bool can_wait)
{
	const size_t expected = info->files ? OCRE_IPC_STDIO_COUNT : 0;

	if (fd_count != expected) {
		fprintf(stderr, "Expected %zu file descriptors, but got %zu\n", expected, fd_count);
		return OCRE_IPC_ERROR_MALFORMED;
	}

	if (info->waits && !can_wait) {
		fprintf(stderr, "Too many requests are waiting for containers\n");
		return OCRE_IPC_ERROR_BUSY;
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

/* Write the messages to where they belong. If there was a failure, add the interesting ones to the answer. This closes
 * both files.
 */
static void release_messages(int fd, int old_stderr, struct ocre_ipc_message *answer)
{
	char *line = NULL;
	size_t size = 0;
	size_t total = 0;

	dup2(old_stderr, STDERR_FILENO);
	close(old_stderr);

	FILE *file = fdopen(fd, "r");
	if (!file) {
		/* cppcheck-suppress doubleFree ; if fdopen() fails, it does not close the file descriptor */
		close(fd);
		return;
	}

	rewind(file);

	while (getline(&line, &size, file) > 0) {
		fputs(line, stderr);
		line[strcspn(line, "\n")] = '\0';

		if (answer->error && strncmp(line, "<inf>", 5) && strncmp(line, "<dbg>", 5) &&
		    total + strlen(line) < MESSAGES_MAX) {
			ocre_ipc_add(answer, "message", line);
			total += strlen(line);
		}
	}

	free(line);
	fclose(file);
}

/* The client does not see the messages of the daemon. So if a request fails, send the reason. */
static void serve(struct local *local, const struct ocre_ipc_message *request, const int *fds, size_t fd_count,
		  int client, bool can_wait, struct ocre_ipc_message *answer)
{
	int old_stderr;
	const int messages = hold_messages(&old_stderr);

	const enum ocre_ipc_error error = check_request(ocre_ipc_get_info(request->request), fd_count, can_wait);

	if (error) {
		answer->error = error;
	} else {
		ocre_local_call(local, request, fd_count ? fds : NULL, client, NULL, answer);
	}

	if (messages >= 0) {
		release_messages(messages, old_stderr, answer);
	}
}

void ocred_helper_run(struct local *local, int client, bool can_wait, bool verbose)
{
	int fds[OCRE_IPC_STDIO_COUNT];
	size_t fd_count = 0;
	struct ocre_ipc_message request = {0};
	struct ocre_ipc_message answer = {0};

	alarm(CLIENT_TIMEOUT_S);
	const enum ocre_ipc_error error = receive_request(client, &request, fds, &fd_count);
	alarm(0);

	const char *name = ocre_ipc_get_info(request.request)->name;

	if (verbose) {
		const char *id = ocre_ipc_get(&request, "id");

		fprintf(stderr, "Request: %s (id=%s)\n", name, id ? id : "none");
	}

	if (!error) {
		serve(local, &request, fds, fd_count, client, can_wait, &answer);
	}

	/* If the container uses the files of the client, it has its own copies */

	for (size_t i = 0; i < fd_count; i++) {
		close(fds[i]);
	}

	alarm(CLIENT_TIMEOUT_S);
	send_answer(client, name, error ? &request : &answer, verbose);
	alarm(0);

	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);
	close(client);
}
