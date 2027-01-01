/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <unistd.h>

#include <sys/socket.h>
#include <netinet/in.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

static int sockets[CONFIG_NET_MAX_CONN];
static int count;

static void release(struct k_work *work)
{
	ARG_UNUSED(work);

	while (count > 0) {
		close(sockets[--count]);
	}
}

static K_WORK_DELAYABLE_DEFINE(release_work, release);

/* As if other programs had many connections. A socket needs a place as soon as it has a port. */
static int take_connections(const struct shell *sh, size_t argc, char **argv)
{
	struct k_work_sync sync;
	const int milliseconds = argc > 1 ? atoi(argv[1]) : 0;

	k_work_cancel_delayable_sync(&release_work, &sync);
	release(NULL);

	if (!milliseconds) {
		return 0;
	}

	while (count < CONFIG_NET_MAX_CONN) {
		const struct sockaddr_in address = {.sin_family = AF_INET};
		const int sock = socket(AF_INET, SOCK_DGRAM, 0);

		if (sock < 0) {
			break;
		}

		sockets[count++] = sock;

		if (bind(sock, (const struct sockaddr *)&address, sizeof(address))) {
			break;
		}
	}

	shell_print(sh, "%d", count);
	k_work_schedule(&release_work, K_MSEC(milliseconds));

	return 0;
}

SHELL_CMD_ARG_REGISTER(take_connections, NULL, "Take all of them for some MILLISECONDS, or give them back",
		       take_connections, 1, 1);
