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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>

static int usage(void)
{
	fprintf(stderr, "Usage: request [-f COUNT] [-l SIZE] [-w MILLISECONDS] [-c] [TEXT]\n"
			"  -f  Send this many files, up to 3\n"
			"  -l  Add this many characters to the last line, and end the request\n"
			"  -w  Wait before reading the answer, or before closing the connection\n"
			"  -c  Do not read the answer\n");

	return EXIT_FAILURE;
}

int main(int argc, char *argv[])
{
	static const int files[] = {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO};
	int opt;
	int count = 0;
	int padding = 0;
	int delay_ms = 0;
	bool leave = false;
	char data[256];
	ssize_t len;

	while ((opt = getopt(argc, argv, "f:l:w:c")) != -1) {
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

	usleep(delay_ms * 1000);

	while (!leave && (len = read(s, data, sizeof(data))) > 0) {
		fwrite(data, 1, len, stdout);
	}

	close(s);

	return EXIT_SUCCESS;
}
