/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <curl/curl.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>

#include "../common/download_errors.h"

/* To connect, and to give up if nothing is received for this long */
#define TIMEOUT_SECONDS ((long)OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS)

/* For the text that tells why a download has failed. libcurl needs at least CURL_ERROR_SIZE. */
#define REASON_SIZE	512

/* The signal that cancels the downloads, or 0. Any thread can get the signal, and all that download have to see it. */
static atomic_int interrupted;

/* The handlers belong to the process. So the first download of several threads takes them, and the last one gives them
 * back.
 */
static pthread_mutex_t signals_mutex = PTHREAD_MUTEX_INITIALIZER;
static int downloads;
static struct sigaction old_int, old_term;

static void handle_signal(int signal)
{
	interrupted = signal;
}

struct progress {
	int fd;	    /* Negative if nobody wants to see it */
	bool shown; /* If the line was started */
};

/* Called by libcurl at least once per second. Anything but zero cancels the download. */
static int show_progress(void *arg, curl_off_t total, curl_off_t received, curl_off_t upload_total, curl_off_t uploaded)
{
	(void)upload_total;
	(void)uploaded;

	struct progress *progress = arg;

	if (progress->fd >= 0 && total > 0) {
		dprintf(progress->fd, "\r%3d%%", (int)(received * 100 / total));
		progress->shown = true;
	}

	return interrupted;
}

/* libcurl calls this for each line of the headers, also of the answers that redirect */
static size_t check_header(char *line, size_t size, size_t count, void *arg)
{
	const char status[] = "HTTP/";
	const char encoding[] = "Transfer-Encoding:";
	const char chunked[] = "chunked";
	size_t len = size * count;
	bool *has_chunks = arg;

	if (len >= strlen(status) && !strncasecmp(line, status, strlen(status))) {
		*has_chunks = false;
	} else if (len > strlen(encoding) && !strncasecmp(line, encoding, strlen(encoding))) {
		while (len && strchr(" \t\r\n", line[len - 1])) {
			len--;
		}

		*has_chunks = len >= strlen(encoding) + strlen(chunked) &&
			      !strncasecmp(line + len - strlen(chunked), chunked, strlen(chunked));
	}

	return size * count;
}

struct output {
	FILE *file;
	int error; /* Why it was not possible to write */
};

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static size_t write_file(char *data, size_t size, size_t count, void *arg)
{
	struct output *output = arg;
	const size_t written = fwrite(data, size, count, output->file);

	if (written < count) {
		output->error = errno;
	}

	return written * size;
}

/* Without a length, only the end of the connection tells that the file is complete. But anybody in the network can
 * close it, and libcurl does not tell if it was the server. This is only important for https: with http, everything can
 * be changed.
 */
static bool can_be_incomplete(CURL *curl, bool has_chunks)
{
	const char *url = NULL;
	curl_off_t length = -1;
	long version = 0;

	curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url);
	curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
	curl_easy_getinfo(curl, CURLINFO_HTTP_VERSION, &version);

	/* Since HTTP/2, the server always tells the end */

	return !has_chunks && length < 0 && version < CURL_HTTP_VERSION_2_0 &&
	       !(url && !strncasecmp(url, "http:", strlen("http:")));
}

/* Why the certificate was not accepted. The result of the verification is the one of the TLS library, and only the
 * values of OpenSSL are known here. libcurl also has a text for each problem.
 */
static void explain_certificate(CURL *curl, const char *server, char *reason)
{
	const curl_version_info_data *info = curl_version_info(CURLVERSION_NOW);
	long result = 0;

	curl_easy_getinfo(curl, CURLINFO_SSL_VERIFYRESULT, &result);

	if (!info->ssl_version || !strstr(info->ssl_version, "OpenSSL")) {
		return;
	}

	switch (result) {
		case 0:
		case 1:
			/* The certificate is fine, so it is the name, which libcurl verifies after it */

			snprintf(reason, REASON_SIZE, ERROR_WRONG_NAME, server);
			break;
		case 9:	 /* X509_V_ERR_CERT_NOT_YET_VALID */
		case 10: /* X509_V_ERR_CERT_HAS_EXPIRED */
			snprintf(reason, REASON_SIZE, ERROR_EXPIRED, server);
			break;
		case 18: /* X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT */
		case 19: /* X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN */
		case 20: /* X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY */
		case 21: /* X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE */
			snprintf(reason, REASON_SIZE, ERROR_NOT_TRUSTED, server);
			break;
		default:
			break;
	}
}

/* Replace the text of libcurl with the one of the other systems, if there is one */
static void explain_error(CURL *curl, CURLcode rc, bool https, const struct output *output, char *reason)
{
	char server[SERVER_SIZE] = "";
	char detail[CURL_ERROR_SIZE];
	const char *url = NULL;
	long error = 0;

	/* It can be another one after a redirection */

	curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url);
	curl_easy_getinfo(curl, CURLINFO_OS_ERRNO, &error);
	get_server(server, url ? url : "");

	switch (rc) {
		case CURLE_OUT_OF_MEMORY:
			strcpy(reason, ERROR_NO_MEMORY);
			break;
		case CURLE_URL_MALFORMAT:
			strcpy(reason, ERROR_INVALID_URL);
			break;
		case CURLE_UNSUPPORTED_PROTOCOL:
			strcpy(reason, https && url && !strncasecmp(url, "http:", strlen("http:")) ? ERROR_NOT_ENCRYPTED
												   : ERROR_SCHEMA);
			break;
		case CURLE_COULDNT_RESOLVE_HOST:
			snprintf(reason, REASON_SIZE, ERROR_ADDRESS, server);
			break;
		case CURLE_COULDNT_CONNECT:
			if (error) {
				snprintf(reason, REASON_SIZE, ERROR_CONNECT, server, strerror((int)error));
			}
			break;
		case CURLE_OPERATION_TIMEDOUT:
			strcpy(reason, ERROR_TOO_SLOW);
			break;
		case CURLE_TOO_MANY_REDIRECTS:
			snprintf(reason, REASON_SIZE, ERROR_REDIRECTIONS, OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
			break;
		case CURLE_WRITE_ERROR:
			snprintf(reason, REASON_SIZE, ERROR_WRITE_FILE, strerror(output->error));
			break;
		case CURLE_GOT_NOTHING:
		case CURLE_PARTIAL_FILE:
		case CURLE_RECV_ERROR:
		case CURLE_SEND_ERROR:
		case CURLE_WEIRD_SERVER_REPLY:
			strcpy(reason, ERROR_ANSWER);
			break;
		case CURLE_SSL_CONNECT_ERROR:
			snprintf(detail, sizeof(detail), "%s", reason);
			snprintf(reason, REASON_SIZE, ERROR_TLS " (%s)", server, detail);
			break;
		case CURLE_PEER_FAILED_VERIFICATION:
			explain_certificate(curl, server, reason);
			break;
		default:
			break;
	}

	if (!reason[0]) {
		snprintf(reason, REASON_SIZE, "%s", curl_easy_strerror(rc));
	}
}

/* The proxy has answered with an error, so the server did not get the request */
static void explain_proxy(CURL *curl, long status, char *reason)
{
	char server[SERVER_SIZE] = "";
	const char *url = NULL;

	curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url);
	get_server(server, url ? url : "");

	if (status == PROXY_STATUS_LOGIN) {
		strcpy(reason, ERROR_PROXY_LOGIN);
	} else {
		snprintf(reason, REASON_SIZE, ERROR_PROXY_REFUSED, server);
	}
}

static int download(const char *url, FILE *file, int messages, char *reason)
{
	bool has_chunks = false;
	struct output output = {.file = file};
	struct progress progress = {.fd = isatty(messages) ? messages : -1};

	CURL *curl = curl_easy_init();
	if (!curl) {
		strcpy(reason, "Failed to initialize libcurl");
		return -1;
	}

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "ocre");
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_file);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &output);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, check_header);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, &has_chunks);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, reason);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, (long)OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, TIMEOUT_SECONDS);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, TIMEOUT_SECONDS);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, show_progress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress);

	/* This is also for the redirections, which could be to a file of this computer, or from https to http, where
	 * anybody in the network can change the image. Without it, do not continue.
	 */

	const bool https = !strncasecmp(url, "https:", strlen("https:"));

#if LIBCURL_VERSION_NUM >= 0x075500
	CURLcode rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, https ? "https" : "http,https");
#else
	CURLcode rc = curl_easy_setopt(curl, CURLOPT_PROTOCOLS,
				       (long)(https ? CURLPROTO_HTTPS : CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif

	/* The certificates to trust, instead of the file of the system. The curl program does the same, but not always
	 * libcurl.
	 */

	const char *ca_file = getenv("SSL_CERT_FILE");
	if (rc == CURLE_OK && ca_file && *ca_file) {
		rc = curl_easy_setopt(curl, CURLOPT_CAINFO, ca_file);
	}

	if (rc == CURLE_OK) {
		rc = curl_easy_perform(curl);

		if (progress.shown) {
			dprintf(messages, "\n");
		}
	}

	/* libcurl only fails if the status is an error. But a redirection without a new URL has no file either, only a
	 * text that explains it.
	 */

	long status = 0;
	long proxy_status = 0;

	/* With https, the proxy has its own answer. This one is zero without a proxy. */

	curl_easy_getinfo(curl, CURLINFO_HTTP_CONNECTCODE, &proxy_status);

	if (rc != CURLE_OK && interrupted) {
		strcpy(reason, "Interrupted");
	} else if (rc != CURLE_OK && proxy_status && proxy_status / 100 != 2) {
		explain_proxy(curl, proxy_status, reason);
	} else if ((rc == CURLE_OK || rc == CURLE_HTTP_RETURNED_ERROR) &&
		   !curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) && status != 200) {
		if (status == PROXY_STATUS_LOGIN) {
			explain_proxy(curl, status, reason);
		} else {
			snprintf(reason, REASON_SIZE, ERROR_STATUS, (int)status);
		}

		rc = CURLE_HTTP_RETURNED_ERROR;
	} else if (rc != CURLE_OK) {
		explain_error(curl, rc, https, &output, reason);
	} else if (can_be_incomplete(curl, has_chunks)) {
		strcpy(reason, ERROR_UNKNOWN_LENGTH);
		rc = CURLE_PARTIAL_FILE;
	}

	curl_easy_cleanup(curl);

	return rc == CURLE_OK ? 0 : -1;
}

/* If the user presses Ctrl-C, the temporary file must still be removed. So the signal only cancels the download. */
static void take_signals(void)
{
	const struct sigaction action = {.sa_handler = handle_signal};

	pthread_mutex_lock(&signals_mutex);

	if (!downloads++) {
		interrupted = 0;

		sigaction(SIGINT, &action, &old_int);
		sigaction(SIGTERM, &action, &old_term);
	}

	pthread_mutex_unlock(&signals_mutex);
}

/* The signal was for the process, and not only for the download. So when nothing is left to clean up, the process gets
 * it again, with the handler that it had.
 */
static void give_signals(void)
{
	int signal = 0;

	pthread_mutex_lock(&signals_mutex);

	if (!--downloads) {
		sigaction(SIGINT, &old_int, NULL);
		sigaction(SIGTERM, &old_term, NULL);

		signal = interrupted;
	}

	pthread_mutex_unlock(&signals_mutex);

	/* Not only this thread, which can have it blocked */

	if (signal) {
		kill(getpid(), signal);
	}
}

/* Open the temporary file, and lock it for as long as it is open. If the system crashed during the last download of the
 * same image, the file is still there, and this one replaces it.
 */
static int open_temporary(const char *path, char *reason)
{
	while (true) {
		struct stat ours, current;

		int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
		if (fd < 0) {
			snprintf(reason, REASON_SIZE, ERROR_CREATE_FILE, path, strerror(errno));
			return -1;
		}

		if (flock(fd, LOCK_EX | LOCK_NB)) {
			if (errno == EWOULDBLOCK) {
				strcpy(reason, "Another download of this image is still running");
			} else {
				snprintf(reason, REASON_SIZE, "Failed to lock file '%s': %s", path, strerror(errno));
			}

			close(fd);
			return -1;
		}

		/* Another download could have finished just before we got the lock, and then this is not the temporary
		 * file anymore
		 */

		if (!fstat(fd, &ours) && !stat(path, &current) && ours.st_dev == current.st_dev &&
		    ours.st_ino == current.st_ino) {
			return fd;
		}

		close(fd);
	}
}

/* Download to an open file. It stays open. */
static int download_to_fd(const char *url, int fd, int messages, char *reason)
{
	int rc = -1;

	/* fclose() closes the duplicate, which does not release the lock */

	int copy = fcntl(fd, F_DUPFD_CLOEXEC, 0);
	FILE *file = copy < 0 || ftruncate(fd, 0) ? NULL : fdopen(copy, "wb");
	if (!file) {
		snprintf(reason, REASON_SIZE, "Failed to open the temporary file: %s", strerror(errno));

		if (copy >= 0) {
			/* cppcheck-suppress doubleFree ; if fdopen() fails, it does not close the file descriptor */
			close(copy);
		}

		return -1;
	}

	if (curl_global_init(CURL_GLOBAL_DEFAULT)) {
		strcpy(reason, "Failed to initialize libcurl");
	} else {
		rc = download(url, file, messages, reason);
		curl_global_cleanup();
	}

	/* This writes what is still in the buffer, so it can fail too. And the data has to be on the disk before the
	 * file gets its final name: after a power failure, some file systems have the name, and not the content.
	 */

	if ((fclose(file) || fsync(fd)) && !rc) {
		snprintf(reason, REASON_SIZE, ERROR_WRITE_FILE, strerror(errno));
		rc = -1;
	}

	return rc;
}

int ocre_platform_download_file(const char *url, const char *filepath, int messages, struct ocre_error *error)
{
	int ret = -1;
	char reason[REASON_SIZE] = "";

	/* If the download fails, there must be no file with the final name. Not even for a moment. The name of an image
	 * cannot begin with a dot.
	 */

	char *temporary = malloc(strlen(filepath) + strlen(".") + 1);
	if (!temporary) {
		ocre_error_set(error, OCRE_ERROR_FAILED, ERROR_NO_MEMORY);
		return -1;
	}

	const char *name = strrchr(filepath, '/');
	name = name ? name + 1 : filepath;

	sprintf(temporary, "%.*s.%s", (int)(name - filepath), filepath, name);

	take_signals();

	int fd = open_temporary(temporary, reason);
	if (fd < 0) {
		goto finish;
	}

	if (!download_to_fd(url, fd, messages, reason)) {
		ret = rename(temporary, filepath);
		if (ret) {
			snprintf(reason, sizeof(reason), ERROR_CREATE_FILE, filepath, strerror(errno));
		}
	}

	if (ret) {
		unlink(temporary);
	}

	/* Only now somebody else can use the temporary file */

	close(fd);

finish:
	if (ret) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "%s", reason);
	}

	free(temporary);
	give_signals();

	return ret;
}
