/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "preload.h"

/* With ocred, the names of these functions are the ones of its client. Check the makefile. */

int ocre_firmware_create_directories(const char *working_directory)
{
	/* Ocre creates the other ones */

	if (mkdir(working_directory, 0755) && errno != EEXIST) {
		printf("Failed to create '%s': %s\n", working_directory, strerror(errno));
		return -1;
	}

	return 0;
}

struct writer {
	const struct ocre_firmware_image *image;
	int fd;
};

static void *write_image(void *arg)
{
	const struct writer *writer = arg;
	size_t done = 0;

	/* If the image is refused, nobody reads the rest */

	while (done < writer->image->size) {
		const ssize_t count = write(writer->fd, writer->image->data + done, writer->image->size - done);

		if (count > 0) {
			done += count;
		} else if (count == 0 || errno != EINTR) {
			break;
		}
	}

	close(writer->fd);

	return NULL;
}

/* Ocre reads an image from a file descriptor, and this one is in the memory of the program. A pipe needs no space. */
static int load_image(struct ocre_context *context, const struct ocre_firmware_image *image)
{
	int fds[2];
	pthread_t thread;
	struct ocre_error error;

	if (pipe2(fds, O_CLOEXEC)) {
		printf("Failed to create a pipe: %s\n", strerror(errno));
		return -1;
	}

	struct writer writer = {.image = image, .fd = fds[1]};

	const int rc = pthread_create(&thread, NULL, write_image, &writer);
	if (rc) {
		printf("Failed to create a thread: %s\n", strerror(rc));
		close(fds[0]);
		close(fds[1]);
		return -1;
	}

	const int ret = ocre_context_load_image(context, fds[0], NULL, NULL, &error);
	if (ret) {
		printf("Failed to load the image '%s': %s\n", image->name, error.text);
		ocre_error_clear(&error);
	}

	close(fds[0]);
	pthread_join(thread, NULL);

	return ret;
}

static void ignore_image(void *arg, const struct ocre_image *image)
{
	(void)arg;
	(void)image;
}

int ocre_firmware_preload(void)
{
	int ret = 0;
	struct ocre_error error;

	if (!ocre_firmware_images[0].name) {
		return 0;
	}

	if (ocre_initialize(NULL)) {
		printf("Failed to initialize the runtime engine\n");
		return -1;
	}

	struct ocre_context *context = ocre_create_context(NULL, &error);
	if (!context) {
		printf("Failed to load the images of the firmware: %s\n", error.text);
		ocre_error_clear(&error);
		ocre_deinitialize();
		return -1;
	}

	for (const struct ocre_firmware_image *image = ocre_firmware_images; image->name; image++) {
		/* The user can have replaced it, so the one with this name stays */

		if (ocre_context_get_images(context, image->name, ignore_image, NULL, NULL) &&
		    load_image(context, image)) {
			ret = -1;
		}
	}

	ocre_destroy_context(context);
	ocre_deinitialize();

	return ret;
}
