/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The first program of the firmware. It prepares everything for the ocre command, and then it is the shell. */

#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#if CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE
#include <nuttx/fs/fs.h>
#include <nuttx/fs/ioctl.h>
#include <nuttx/mtd/mtd.h>
#endif

#include "command.h"
#include "preload.h"

#define START_INTERVAL_US 20000

int nsh_main(int argc, char *argv[]);
int ocred_main(int argc, char *argv[]);

/* For temporary files. Some boards already have it. */
static void mount_temporary(void)
{
	struct stat st;

	if (stat(CONFIG_LIBC_TMPDIR, &st) && mount(NULL, CONFIG_LIBC_TMPDIR, "tmpfs", 0, NULL)) {
		printf("Failed to mount '%s': %s\n", CONFIG_LIBC_TMPDIR, strerror(errno));
	}
}

#if CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE

/* So everything works in the same way as with a real flash, also what the file system cannot do */
static int create_flash(const char *device)
{
	uint8_t *memory = malloc(CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE);
	struct mtd_dev_s *mtd = memory ? rammtd_initialize(memory, CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE) : NULL;

	if (!mtd || MTD_IOCTL(mtd, MTDIOC_BULKERASE, 0) < 0 || register_mtddriver(device, mtd, 0600, NULL) < 0) {
		printf("Failed to create '%s'\n", device);
		return -1;
	}

	return 0;
}

#endif

static int mount_storage(void)
{
	const char *device = CONFIG_OCRE_FIRMWARE_DEVICE;
	const char *filesystem = CONFIG_OCRE_FIRMWARE_FILESYSTEM;

	if (!*filesystem) {
		return 0;
	}

#if CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE
	if (create_flash(device)) {
		return -1;
	}
#endif

	if (mount(*device ? device : NULL, CONFIG_OCRE_FIRMWARE_MOUNT_POINT, filesystem, 0,
		  CONFIG_OCRE_FIRMWARE_MOUNT_OPTIONS)) {
		printf("Failed to mount '%s': %s\n", CONFIG_OCRE_FIRMWARE_MOUNT_POINT, strerror(errno));
		return -1;
	}

	return 0;
}

/* Returns false if ocred does not listen yet */
static bool wait_for_daemon(void)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	strlcpy(address.sun_path, CONFIG_OCRE_SOCKET_PATH, sizeof(address.sun_path));

	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0) {
		return false;
	}

	const bool listens = !connect(s, (const struct sockaddr *)&address, sizeof(address));
	if (listens) {
		/* This is not a command. But ocred only refuses it when it is ready for commands. If it ends, this
		 * returns too.
		 */

		const struct command_header header = {.size = 0};
		int32_t result;

		if (send(s, &header, sizeof(header), MSG_NOSIGNAL) == sizeof(header)) {
			(void)recv(s, &result, sizeof(result), 0);
		}
	}

	close(s);

	return listens;
}

static void start_daemon(void)
{
	int pid = task_create("ocred", CONFIG_SYSTEM_OCRE_DAEMON_PRIORITY, CONFIG_SYSTEM_OCRE_DAEMON_STACKSIZE,
			      ocred_main, NULL);
	if (pid < 0) {
		printf("Failed to start ocred: %s\n", strerror(errno));
		return;
	}

	/* If it fails, it writes why, and ends */

	while (!wait_for_daemon() && !kill(pid, 0)) {
		usleep(START_INTERVAL_US);
	}
}

int main(int argc, char *argv[])
{
	mount_temporary();

	/* If something fails, the user can still find out more in the shell */

	if (!mount_storage() && !ocre_firmware_preload(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY)) {
		start_daemon();
	}

	return nsh_main(argc, argv);
}
