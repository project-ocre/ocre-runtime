/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
	CURL *curl;
	ocre_platform_download_write write;
	void *arg;
};

static size_t write_data(char *data, size_t size, size_t count, void *arg)
{
	const struct output *output = arg;
	long status = 0;

	/* Any other answer has a text that explains it, and not the file. The status is the reason, and not this text.
	 */

	curl_easy_getinfo(output->curl, CURLINFO_RESPONSE_CODE, &status);
	if (status != 200) {
		return size * count;
	}

	return output->write(output->arg, data, size * count) ? 0 : size * count;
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
static void explain_error(CURL *curl, CURLcode rc, bool https, char *reason)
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
			strcpy(reason, ERROR_WRITE);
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

static int download(const char *url, struct output *output, int messages, char *reason)
{
	bool has_chunks = false;
	struct progress progress = {.fd = isatty(messages) ? messages : -1};

	CURL *curl = curl_easy_init();
	if (!curl) {
		strcpy(reason, "Failed to initialize libcurl");
		return -1;
	}

	output->curl = curl;

	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "ocre");
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_data);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, output);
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
		explain_error(curl, rc, https, reason);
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

int ocre_platform_download(const char *url, ocre_platform_download_write write, void *arg, int messages,
			   struct ocre_error *error)
{
	int ret = -1;
	char reason[REASON_SIZE] = "";
	struct output output = {.write = write, .arg = arg};

	take_signals();

	if (curl_global_init(CURL_GLOBAL_DEFAULT)) {
		strcpy(reason, "Failed to initialize libcurl");
	} else {
		ret = download(url, &output, messages, reason);
		curl_global_cleanup();
	}

	if (ret) {
		/* If it was write(), the reason is already there, and stays */

		ocre_error_set(error, OCRE_ERROR_FAILED, "%s", reason);
		(void)write(arg, NULL, 0);
	}

	give_signals();

	return ret;
}
