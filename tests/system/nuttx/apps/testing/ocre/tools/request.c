/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* request: send any bytes to ocred, and print the answer. test_cli.py needs it, to see what ocred does with clients
 * that are not the ocre command. The text of the request has '%' instead of line feeds, because the shell cannot send
 * them.
 */

#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>

static int usage(void)
{
	fprintf(stderr,
		"Usage: request [-f COUNT] [-l SIZE] [-w MILLISECONDS] [-c] [-k MILLISECONDS] [TEXT]\n"
		"  -f  Send this many files, up to 3\n"
		"  -l  Add this many characters to the last line, and end the request\n"
		"  -w  Wait before reading the answer, or before closing the connection\n"
		"  -c  Do not read the answer\n"
		"  -k  Keep the connection for more requests, but leave after this time without anything to read\n");

	return EXIT_FAILURE;
}

int main(int argc, char *argv[])
{
	static const int files[] = {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO};
	int opt;
	int count = 0;
	int padding = 0;
	int delay_ms = 0;
	int keep_ms = -1;
	bool leave = false;
	char data[256];
	ssize_t len;

	while ((opt = getopt(argc, argv, "f:l:w:ck:")) != -1) {
		switch (opt) {
			case 'f':
				count = atoi(optarg);
				break;
			case 'l':
				padding = atoi(optarg);
				break;
			case 'w':
				delay_ms = atoi(optarg);
				break;
			case 'c':
				leave = true;
				break;
			case 'k':
				keep_ms = atoi(optarg);
				break;
			default:
				return usage();
		}
	}

	if (argc - optind > 1) {
		return usage();
	}

	const int s = ocre_platform_local_connect(CONFIG_OCRE_SOCKET_PATH);
	if (s < 0) {
		perror("connect");
		return EXIT_FAILURE;
	}

	/* If something fails, ocred does not want to read all of it. The answer tells why. */

	char *text = optind < argc ? argv[optind] : "";
	const size_t size = strlen(text);

	for (char *c = text; *c; c++) {
		*c = *c == '%' ? '\n' : *c;
	}

	int rc = size ? ocre_platform_local_send(s, text, size, files, count) : 0;

	memset(data, 'a', sizeof(data));

	for (int left = padding; !rc && left > 0; left -= sizeof(data)) {
		rc = ocre_platform_local_send(s, data, left < (int)sizeof(data) ? left : (int)sizeof(data), NULL, 0);
	}

	if (!rc && padding) {
		ocre_platform_local_send(s, "\n\n", 2, NULL, 0);
	}

	/* This was the only request. Without this, ocred keeps the connection, and waits for the next one. */

	if (size && !leave && keep_ms < 0) {
		shutdown(s, SHUT_WR);
	}

	usleep(delay_ms * 1000);

	struct pollfd pfd = {.fd = s, .events = POLLIN};

	while (!leave && poll(&pfd, 1, keep_ms) > 0 && (len = read(s, data, sizeof(data))) > 0) {
		fwrite(data, 1, len, stdout);
		fflush(stdout);
	}

	close(s);

	return EXIT_SUCCESS;
}
