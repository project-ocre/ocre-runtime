/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <netutils/webclient.h>

#include <ocre/platform/download.h>

/* The complete request has to fit, with the longest URL that the web client accepts */
#define BUFFER_SIZE    (CONFIG_WEBCLIENT_MAXFILENAME + CONFIG_WEBCLIENT_MAXHOSTNAME + 1024)

/* If the system crashes, this file is still there, and the next download replaces it. So there is never more than one.
 * The name of an image cannot begin with a dot.
 */
#define TEMPORARY_NAME ".download"

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

struct download {
	char buffer[BUFFER_SIZE];
	int fd;
	int messages;
	int redirections;
	bool explained; /* The user already knows what failed */
};

static int write_all(char **buffer, int offset, int end, int *size, void *arg)
{
	const struct download *download = arg;

	(void)size;

	while (offset < end) {
		ssize_t written = write(download->fd, *buffer + offset, end - offset);
		if (written < 0 && errno == EINTR) {
			continue;
		}
		if (written <= 0) {
			return written ? -errno : -EIO;
		}

		offset += written;
	}

	return 0;
}

/* The web client calls this for each line of the header, and follows the redirections itself */

static int check_header(const char *line, bool truncated, void *arg)
{
	struct download *download = arg;
	const char location[] = "Location: ";

	(void)truncated;

	if (strncasecmp(line, location, strlen(location))) {
		return 0;
	}

	if (++download->redirections > OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS) {
		dprintf(download->messages, "Too many redirections. The maximum is %d\n",
			OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
		download->explained = true;
		return -ELOOP;
	}

	return 0;
}

static int download_to_fd(const char *url, int fd, int messages)
{
	struct webclient_context context;
	char reason[40] = "";

	struct download *download = calloc(1, sizeof(*download));
	if (!download) {
		dprintf(messages, "Failed to allocate memory for the download\n");
		return -1;
	}

	download->fd = fd;
	download->messages = messages;

	webclient_set_defaults(&context);
	context.protocol_version = WEBCLIENT_PROTOCOL_VERSION_HTTP_1_1;
	context.method = "GET";
	context.url = url;
	context.buffer = download->buffer;
	context.buflen = sizeof(download->buffer);
	context.sink_callback = write_all;
	context.sink_callback_arg = download;
	context.header_callback = check_header;
	context.header_callback_arg = download;
	context.http_reason = reason;
	context.http_reason_len = sizeof(reason);

	int rc = webclient_perform(&context);

	const bool explained = download->explained;

	free(download);

	if (rc < 0) {
		if (rc == -E2BIG) {
			dprintf(messages, "Failed to download '%.64s': the URL, or a line of the answer, is too long\n",
				url);
		} else if (!explained) {
			dprintf(messages, "Failed to download '%s': %s\n", url, strerror(-rc));
		}

		return -1;
	}

	if (context.http_status != 200) {
		dprintf(messages, "Failed to download '%s': the server answered %u %s\n", url, context.http_status,
			reason);
		return -1;
	}

	return 0;
}

static int download_file(const char *url, const char *path, int messages)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		dprintf(messages, "Failed to create file '%s': %s\n", path, strerror(errno));
		return -1;
	}

	int rc = download_to_fd(url, fd, messages);

	/* This writes what is still in the buffers, so it can fail too */

	if (close(fd) && !rc) {
		dprintf(messages, "Failed to write file '%s': %s\n", path, strerror(errno));
		rc = -1;
	}

	if (rc) {
		unlink(path);
	}

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages)
{
	int rc = -1;

	if (pthread_mutex_trylock(&mutex)) {
		dprintf(messages, "Another download is still running\n");
		return -1;
	}

	const char *name = strrchr(filepath, '/');
	const int directory_len = name ? name + 1 - filepath : 0;

	char *temporary = malloc(directory_len + sizeof(TEMPORARY_NAME));
	if (!temporary) {
		dprintf(messages, "Failed to allocate memory for the path of the file\n");
		goto finish;
	}

	sprintf(temporary, "%.*s" TEMPORARY_NAME, directory_len, filepath);

	/* The final name only exists after the download is complete */

	rc = download_file(url, temporary, messages);
	if (!rc && rename(temporary, filepath)) {
		dprintf(messages, "Failed to create file '%s': %s\n", filepath, strerror(errno));
		unlink(temporary);
		rc = -1;
	}

	free(temporary);

finish:
	pthread_mutex_unlock(&mutex);

	return rc;
}
