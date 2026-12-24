/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>

#include <ocre/platform/download.h>

#define TEMPORARY_SUFFIX	".XXXXXX"

#define CONNECT_TIMEOUT_SECONDS 30L

/* Give up if nothing is received for this long */
#define STALL_TIMEOUT_SECONDS	60L

static volatile sig_atomic_t interrupted;

static void handle_signal(int signal)
{
	(void)signal;

	interrupted = 1;
}

/* Called by libcurl at least once per second. Anything but zero cancels the download. */
static int progress(void *arg, curl_off_t total, curl_off_t received, curl_off_t upload_total, curl_off_t uploaded)
{
	(void)upload_total;
	(void)uploaded;

	const int *fd = arg;

	if (*fd >= 0 && total > 0) {
		dprintf(*fd, "\r%3d%%", (int)(received * 100 / total));
	}

	return interrupted;
}

static int download(const char *url, FILE *file, int messages)
{
	char message[CURL_ERROR_SIZE] = "";
	int progress_fd = isatty(messages) ? messages : -1;

	CURL *curl = curl_easy_init();
	if (!curl) {
		dprintf(messages, "Failed to initialize libcurl\n");
		return -1;
	}

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "ocre");
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, file);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, message);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, CONNECT_TIMEOUT_SECONDS);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, STALL_TIMEOUT_SECONDS);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress_fd);

	/* This is also for the redirections, which could be to a file of this computer. Without it, do not continue. */

#if LIBCURL_VERSION_NUM >= 0x075500
	CURLcode rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
#else
	CURLcode rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif

	if (rc == CURLE_OK) {
		rc = curl_easy_perform(curl);

		if (progress_fd >= 0) {
			dprintf(messages, "\n");
		}
	}

	if (rc != CURLE_OK) {
		dprintf(messages, "Failed to download '%s': %s\n", url,
			interrupted  ? "interrupted"
			: message[0] ? message
				     : curl_easy_strerror(rc));
	}

	curl_easy_cleanup(curl);

	return rc == CURLE_OK ? 0 : -1;
}

/* If the user presses Ctrl-C, the temporary file must still be removed */
static int download_interruptible(const char *url, FILE *file, int messages)
{
	const struct sigaction action = {.sa_handler = handle_signal};
	struct sigaction old_int, old_term;

	interrupted = 0;

	sigaction(SIGINT, &action, &old_int);
	sigaction(SIGTERM, &action, &old_term);

	int rc = download(url, file, messages);

	sigaction(SIGINT, &old_int, NULL);
	sigaction(SIGTERM, &old_term, NULL);

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages)
{
	int ret = -1;
	FILE *file = NULL;

	/* If the download fails, there must be no file with the final name. Not even for a moment. */

	char *temporary = malloc(strlen(filepath) + strlen(".") + strlen(TEMPORARY_SUFFIX) + 1);
	if (!temporary) {
		dprintf(messages, "Failed to allocate memory for the path of the file\n");
		return -1;
	}

	/* If the system crashes, this file is still there. The name of an image cannot begin with a dot. */

	const char *name = strrchr(filepath, '/');
	name = name ? name + 1 : filepath;

	sprintf(temporary, "%.*s.%s" TEMPORARY_SUFFIX, (int)(name - filepath), filepath, name);

	int fd = mkostemp(temporary, O_CLOEXEC);
	if (fd < 0) {
		dprintf(messages, "Failed to create file '%s': %s\n", temporary, strerror(errno));
		free(temporary);
		return -1;
	}

	/* A temporary file is only for its owner. Use the same permissions of any other file. */

	mode_t mask = umask(0);
	umask(mask);

	if (fchmod(fd, 0666 & ~mask) || !(file = fdopen(fd, "wb"))) {
		dprintf(messages, "Failed to open file '%s': %s\n", temporary, strerror(errno));
		close(fd);
		goto finish;
	}

	if (curl_global_init(CURL_GLOBAL_DEFAULT)) {
		dprintf(messages, "Failed to initialize libcurl\n");
		fclose(file);
		goto finish;
	}

	int rc = download_interruptible(url, file, messages);

	curl_global_cleanup();

	/* This writes what is still in the buffer, so it can fail too */

	if (fclose(file) && !rc) {
		dprintf(messages, "Failed to write file '%s': %s\n", temporary, strerror(errno));
		rc = -1;
	}

	if (rc) {
		goto finish;
	}

	if (rename(temporary, filepath)) {
		dprintf(messages, "Failed to create file '%s': %s\n", filepath, strerror(errno));
		goto finish;
	}

	ret = 0;

finish:
	if (ret) {
		unlink(temporary);
	}

	free(temporary);

	return ret;
}
