/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The first program of the firmware. It prepares everything for the ocre command, and then it is the shell. */

#include <errno.h>
#include <fcntl.h>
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

/* The board has no flash, so there is a simulated one. Its content is in a file, or in RAM. */
#if defined(CONFIG_OCRE_FIRMWARE_FLASH_FILE) || CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE
#define SIMULATE_FLASH
#include <nuttx/fs/fs.h>
#include <nuttx/fs/ioctl.h>
#include <nuttx/mtd/mtd.h>
#endif

/* The simulator has the network of the computer, and so its DNS servers */
#if defined(CONFIG_NETDB_RESOLVCONF) && defined(CONFIG_SIM_HOSTFS)
#define COPY_NAME_SERVERS
#endif

#include "pins.h"
#include "preload.h"

#define START_INTERVAL_US 20000

/* Where the files of the computer are, for the simulator */
#define HOST_DIRECTORY	  "/host"
#define HOST_ETC	  "/host-etc"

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

#ifdef COPY_NAME_SERVERS

/* A copy, so that nothing in the simulator can change the file of the computer */
static void copy_name_servers(void)
{
	char data[256];
	ssize_t size;

	if (mount(NULL, HOST_ETC, "hostfs", 0, "fs=/etc")) {
		return;
	}

	const int from = open(HOST_ETC "/resolv.conf", O_RDONLY | O_CLOEXEC);
	const int to = open(CONFIG_NETDB_RESOLVCONF_PATH, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	while (from >= 0 && to >= 0 && (size = read(from, data, sizeof(data))) > 0) {
		if (write(to, data, size) != size) {
			break;
		}
	}

	if (from >= 0) {
		close(from);
	}

	if (to >= 0) {
		close(to);
	}

	umount(HOST_ETC);
}

#endif

#ifdef CONFIG_DRIVERS_VIRTIO_RNG

/* The generator is an option of QEMU. Without it, there are no numbers at all, and not some that others can predict. */
static void check_random_numbers(void)
{
	struct stat st;

	if (stat("/dev/urandom", &st)) {
		printf("There are no random numbers, so https, SSH and containers without a name do not work. "
		       "Start QEMU with this option: -device virtio-rng-device,bus=virtio-mmio-bus.1\n");
	}
}

#endif

#ifdef CONFIG_OCRE_FIRMWARE_FLASH_FILE

/* It only gets its name when it is complete, so the next start of the simulator never finds a part of it */
static int create_flash_file(const char *path)
{
	static const char new_path[] = HOST_DIRECTORY "/" CONFIG_OCRE_FIRMWARE_FLASH_FILE ".new";
	char data[4096];
	bool complete = true;
	const int fd = open(new_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	if (fd < 0) {
		return -1;
	}

	memset(data, 0xff, sizeof(data));

	for (size_t size = 0; complete && size < CONFIG_OCRE_FIRMWARE_FLASH_FILE_SIZE; size += sizeof(data)) {
		complete = write(fd, data, sizeof(data)) == sizeof(data);
	}

	if (close(fd) || !complete || rename(new_path, path)) {
		unlink(new_path);
		return -1;
	}

	return 0;
}

/* Only for the simulator, where NuttX can use the files of the computer */
static struct mtd_dev_s *open_flash_file(void)
{
	static const char path[] = HOST_DIRECTORY "/" CONFIG_OCRE_FIRMWARE_FLASH_FILE;
	struct stat st;

	if (mount(NULL, HOST_DIRECTORY, "hostfs", 0, "fs=.")) {
		return NULL;
	}

	if (stat(path, &st) && create_flash_file(path)) {
		return NULL;
	}

	return filemtd_initialize(path, 0, CONFIG_FILEMTD_BLOCKSIZE, CONFIG_FILEMTD_ERASESIZE);
}

#endif

#if CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE

static struct mtd_dev_s *create_ram_flash(void)
{
	uint8_t *memory = malloc(CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE);
	struct mtd_dev_s *mtd = memory ? rammtd_initialize(memory, CONFIG_OCRE_FIRMWARE_RAM_FLASH_SIZE) : NULL;

	return mtd && MTD_IOCTL(mtd, MTDIOC_BULKERASE, 0) >= 0 ? mtd : NULL;
}

#endif

#ifdef SIMULATE_FLASH

/* So everything works in the same way as with a real flash, also what the file system cannot do */
static int create_flash(const char *device)
{
#ifdef CONFIG_OCRE_FIRMWARE_FLASH_FILE
	struct mtd_dev_s *mtd = open_flash_file();
#else
	struct mtd_dev_s *mtd = create_ram_flash();
#endif

	if (!mtd || register_mtddriver(device, mtd, 0600, NULL) < 0) {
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

#ifdef SIMULATE_FLASH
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

#ifdef CONFIG_SYSTEM_OCRE_DAEMON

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
		/* It only answers when it is ready. If it ends, this returns too. */

		static const char request[] = "ocre 1 info\n\n";
		char byte;

		if (send(s, request, strlen(request), MSG_NOSIGNAL) > 0) {
			(void)recv(s, &byte, 1, 0);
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

#else

/* Without ocred, a program of the shell uses the Ocre Library, such as the mini and demo samples */
static void start_daemon(void)
{
}

#endif

int main(int argc, char *argv[])
{
	mount_temporary();
#ifdef CONFIG_DEV_GPIO
	ocre_firmware_register_pins();
#endif
#ifdef COPY_NAME_SERVERS
	copy_name_servers();
#endif
#ifdef CONFIG_DRIVERS_VIRTIO_RNG
	check_random_numbers();
#endif
#if defined(CONFIG_OCRE_DOWNLOAD_HTTPS) && defined(CONFIG_OCRE_TLS_TEST_RANDOM)
	printf("Others can predict the random numbers of this simulator, so https is not secure here\n");
#endif

	/* If something fails, the user can still find out more in the shell */

	if (!mount_storage() && !ocre_firmware_create_directories(CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY)) {
		start_daemon();
		(void)ocre_firmware_preload();
	}

	return nsh_main(argc, argv);
}
