/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include <ocre/platform/config.h>

#include "command.h"

/* There can be several of these programs at the same time, in different terminals. In a flat build, they would share
 * the global variables, so there are none.
 */

static int connect_daemon(void)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	strlcpy(address.sun_path, CONFIG_OCRE_SOCKET_PATH, sizeof(address.sun_path));

	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0) {
		perror("socket");
		return -1;
	}

	if (connect(s, (const struct sockaddr *)&address, sizeof(address))) {
		fprintf(stderr, "Failed to connect to ocred: %s. Is it running? Start it with 'ocred &'\n",
			strerror(errno));
		close(s);
		return -1;
	}

	return s;
}

static int send_all(int s, const char *data, size_t len)
{
	while (len) {
		ssize_t sent = send(s, data, len, MSG_NOSIGNAL);
		if (sent < 0 && errno == EINTR) {
			continue;
		}
		if (sent <= 0) {
			return -1;
		}

		data += sent;
		len -= sent;
	}

	return 0;
}

static int send_header(int s, size_t size)
{
	const int fds[COMMAND_FD_COUNT] = {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO};
	struct command_header header = {.size = size};
	struct iovec iov = {.iov_base = &header, .iov_len = sizeof(header)};
	union {
		struct cmsghdr header;
		char buffer[CMSG_SPACE(sizeof(fds))];
	} control = {0};
	struct msghdr message = {
		.msg_iov = &iov,
		.msg_iovlen = 1,
		.msg_control = control.buffer,
		.msg_controllen = sizeof(control.buffer),
	};

	struct cmsghdr *cmsg = CMSG_FIRSTHDR(&message);
	cmsg->cmsg_level = SOL_SOCKET;
	cmsg->cmsg_type = SCM_RIGHTS;
	cmsg->cmsg_len = CMSG_LEN(sizeof(fds));
	memcpy(CMSG_DATA(cmsg), fds, sizeof(fds));

	return sendmsg(s, &message, MSG_NOSIGNAL) == sizeof(header) ? 0 : -1;
}

static int send_command(int s, int argc, char *argv[])
{
	size_t size = 0;

	for (int i = 0; i < argc; i++) {
		size += strlen(argv[i]) + 1;
	}

	if (size > COMMAND_MAX_SIZE) {
		fprintf(stderr, "The command is too long\n");
		return -1;
	}

	/* If this fails, then ocred has already closed the connection, and the result tells why */

	int rc = send_header(s, size);

	for (int i = 0; !rc && i < argc; i++) {
		rc = send_all(s, argv[i], strlen(argv[i]) + 1);
	}

	return 0;
}

/* Ctrl-C only has to end the wait */
static void interrupt(int signum)
{
	(void)signum;
}

/* SIGINT is blocked, except while waiting. Returns the exit status, or negative on failure. */
static int wait_for_result(int s, const sigset_t *wait_mask)
{
	int32_t result;
	size_t len = 0;
	const char byte = COMMAND_INTERRUPT;
	struct pollfd pfd = {.fd = s, .events = POLLIN};

	while (len < sizeof(result)) {
		if (ppoll(&pfd, 1, NULL, wait_mask) < 0) {
			if (errno == EINTR && !send_all(s, &byte, 1)) {
				continue;
			}

			break;
		}

		ssize_t received = read(s, (char *)&result + len, sizeof(result) - len);
		if (received <= 0) {
			break;
		}

		len += received;
	}

	if (len < sizeof(result)) {
		fprintf(stderr, "The connection to ocred was closed before the end of the command\n");
		return -1;
	}

	if (result == COMMAND_RESULT_BUSY) {
		fprintf(stderr, "Too many commands are running\n");
	}

	return result;
}

int main(int argc, char *argv[])
{
	int ret = -1;
	sigset_t signals, wait_mask;
	const struct sigaction action = {.sa_handler = interrupt};

	sigemptyset(&signals);
	sigaddset(&signals, SIGINT);
	sigprocmask(SIG_BLOCK, &signals, &wait_mask);
	sigaction(SIGINT, &action, NULL);
	sigdelset(&wait_mask, SIGINT);

	int s = connect_daemon();
	if (s < 0) {
		return EXIT_FAILURE;
	}

	if (!send_command(s, argc, argv)) {
		ret = wait_for_result(s, &wait_mask);
	}

	close(s);

	/* The same numbers as on the other systems. Without a result, the command has failed. */

	return ret < 0 ? EXIT_FAILURE : ret;
}
