/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* silent: connect to ocred, and send nothing. It ends when ocred closes the connection or answers, or after the number
 * of seconds of its argument. test_cli.py needs it, to see that such a program does not block the others.
 */

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};
	const int seconds = argc > 1 ? atoi(argv[1]) : 60;

	strlcpy(address.sun_path, CONFIG_OCRE_SOCKET_PATH, sizeof(address.sun_path));

	const int s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s < 0 || connect(s, (const struct sockaddr *)&address, sizeof(address))) {
		perror("connect");
		return EXIT_FAILURE;
	}

	struct pollfd pfd = {.fd = s, .events = POLLIN};

	const int rc = poll(&pfd, 1, seconds * 1000);

	close(s);

	/* It succeeds if ocred did not wait for us */

	return rc > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
