/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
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

#if LIBCURL_VERSION_NUM < 0x080700
#include "../common/no_proxy.h"
#endif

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
static int open_downloads;
static struct sigaction old_int, old_term;

static pthread_mutex_t libcurl_mutex = PTHREAD_MUTEX_INITIALIZER;

/* The handle of libcurl stays the same, so that it can use the connections again */
struct ocre_platform_downloads {
	CURL *curl;
};

static void handle_signal(int signal)
{
	interrupted = signal;
}

struct progress {
	int fd;	    /* Negative if nobody wants to see it */
	bool shown; /* If the line was started */
};

/* Nobody has to see it. A terminal that is full must not stop the download, and it must still be possible to end it. */
static void write_progress(int fd, const char *text)
{
	struct pollfd pfd = {.fd = fd, .events = POLLOUT};

	if (!interrupted && poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLOUT)) {
		(void)!write(fd, text, strlen(text));
	}
}

/* Called by libcurl at least once per second. Anything but zero cancels the download. */
static int show_progress(void *arg, curl_off_t total, curl_off_t received, curl_off_t upload_total, curl_off_t uploaded)
{
	(void)upload_total;
	(void)uploaded;

	struct progress *progress = arg;

	if (progress->fd >= 0 && total > 0) {
		char text[sizeof("\r100%")];

		snprintf(text, sizeof(text), "\r%3d%%", (int)(received * 100 / total));
		write_progress(progress->fd, text);
		progress->shown = true;
	}

	return interrupted;
}

struct transfer {
	CURL *curl;
	const struct ocre_platform_request *request;
	bool has_chunks;
	char *certificates; /* NULL if there are no special ones */
};

/* The status of the last answer. It can also be the one of the proxy, or of a redirection. */
static int get_status(CURL *curl)
{
	long status = 0;

	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);

	return (int)status;
}

/* Only the line of a header has a name, and there can be one at the end of the data */
static void tell_header(const struct ocre_platform_request *request, const char *line, size_t len)
{
	const char *colon = memchr(line, ':', len);

	/* The complete URL of a redirection comes later */

	if (!request->header || !colon ||
	    (request->keep_redirection && !strncasecmp(line, "Location:", strlen("Location:")))) {
		return;
	}

	char *copy = strndup(line, len);

	if (copy) {
		char *value = copy + (colon - line);

		*value++ = '\0';
		request->header(request->arg, copy, value + strspn(value, " \t"));
		free(copy);
	}
}

/* libcurl calls this for each line of the headers, also of the answers that redirect */
static size_t check_header(char *line, size_t size, size_t count, void *arg)
{
	const char status[] = "HTTP/";
	const char encoding[] = "Transfer-Encoding:";
	const char chunked[] = "chunked";
	size_t len = size * count;
	struct transfer *transfer = arg;
	const struct ocre_platform_request *request = transfer->request;

	while (len && strchr(" \t\r\n", line[len - 1])) {
		len--;
	}

	if (len >= strlen(status) && !strncasecmp(line, status, strlen(status))) {
		transfer->has_chunks = false;

		if (request->status) {
			*request->status = get_status(transfer->curl);
		}

		return size * count;
	}

	if (len > strlen(encoding) && !strncasecmp(line, encoding, strlen(encoding))) {
		transfer->has_chunks = len >= strlen(encoding) + strlen(chunked) &&
				       !strncasecmp(line + len - strlen(chunked), chunked, strlen(chunked));
	}

	tell_header(request, line, len);

	return size * count;
}

static bool has_file(const struct ocre_platform_request *request, int status)
{
	return status == 200 || (request->status && status == 206);
}

static size_t write_data(char *data, size_t size, size_t count, void *arg)
{
	const struct transfer *transfer = arg;

	/* Any other answer has a text that explains it, and not the file. The status is the reason, and not this text.
	 */

	if (!has_file(transfer->request, get_status(transfer->curl))) {
		return size * count;
	}

	return transfer->request->write(transfer->request->arg, data, size * count) ? 0 : size * count;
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

/* If the last request, which was for this URL, went to a proxy. The older versions of libcurl do not tell. */
static bool used_proxy(CURL *curl, const char *url)
{
#if LIBCURL_VERSION_NUM >= 0x080700
	long used = 0;

	(void)url;

	curl_easy_getinfo(curl, CURLINFO_USED_PROXY, &used);

	return used;
#else
	/* libcurl does not use HTTP_PROXY */

	static const char *const https_names[] = {"https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY"};
	static const char *const http_names[] = {"http_proxy", "all_proxy", "ALL_PROXY", ""};
	const char *const *names = strncasecmp(url, "https:", strlen("https:")) ? http_names : https_names;
	const char *host = "";
	const char *exceptions = getenv("no_proxy");
	const size_t host_len = strstr(url, "://") ? find_host(url, &host) : 0;
	bool found = false;

	(void)curl;

	exceptions = exceptions ? exceptions : getenv("NO_PROXY");

	for (size_t i = 0; i < sizeof(http_names) / sizeof(http_names[0]) && !found; i++) {
		const char *value = getenv(names[i]);

		found = value && *value;
	}

	return found && !(exceptions && host_len && is_excluded(exceptions, host, host_len));
#endif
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
			/* With a proxy, the text of libcurl has its name. It is not the server that refuses. */

			if (error && !(reason[0] && url && used_proxy(curl, url))) {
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

/* With https, a proxy cannot change the answer of the server */
static bool is_from_proxy(CURL *curl)
{
	const char *url = NULL;

	curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url);

	return url && !strncasecmp(url, "http:", strlen("http:")) && used_proxy(curl, url);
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

/* libcurl has only one place for the certificates, so the special ones and the usual ones have to be together there */
static char *join_certificates(const char *special, const char *path)
{
	long size = 0;
	const size_t len = strlen(special);
	FILE *file = path ? fopen(path, "re") : NULL;

	if (file && (fseek(file, 0, SEEK_END) || (size = ftell(file)) < 0 || fseek(file, 0, SEEK_SET))) {
		size = 0;
	}

	char *all = malloc(len + 1 + (size_t)size + 1);

	if (all) {
		memcpy(all, special, len);
		all[len] = '\n';
		all[len + 1 + (size ? fread(all + len + 1, 1, (size_t)size, file) : 0)] = '\0';
	}

	if (file) {
		fclose(file);
	}

	return all;
}

/* The certificates to trust, instead of the file of the system. The curl program does the same, but not always
 * libcurl.
 */
static CURLcode set_certificates(struct transfer *transfer)
{
	const char *file = getenv("SSL_CERT_FILE");
	const char *special = transfer->request->certificates;

	file = file && *file ? file : NULL;

	/* In some distributions, libcurl also has a directory with the certificates of the system */

	const CURLcode rc = file ? curl_easy_setopt(transfer->curl, CURLOPT_CAPATH, NULL) : CURLE_OK;

	if (rc) {
		return rc;
	}

	if (!special) {
		return file ? curl_easy_setopt(transfer->curl, CURLOPT_CAINFO, file) : CURLE_OK;
	}

	transfer->certificates = join_certificates(special, file ? file : curl_version_info(CURLVERSION_NOW)->cainfo);

	if (!transfer->certificates) {
		return CURLE_OUT_OF_MEMORY;
	}

	struct curl_blob blob = {
		.data = transfer->certificates,
		.len = strlen(transfer->certificates),
		.flags = CURL_BLOB_NOCOPY,
	};

	return curl_easy_setopt(transfer->curl, CURLOPT_CAINFO_BLOB, &blob);
}

static struct curl_slist *make_headers(const char *const *headers)
{
	struct curl_slist *list = NULL;

	for (; headers && *headers; headers++) {
		struct curl_slist *longer = curl_slist_append(list, *headers);

		if (!longer) {
			curl_slist_free_all(list);
			return NULL;
		}

		list = longer;
	}

	return list;
}

static CURLcode perform(struct transfer *transfer, char *reason)
{
	CURL *curl = transfer->curl;
	const struct ocre_platform_request *request = transfer->request;
	const char *url = request->url;
	struct progress progress = {.fd = isatty(request->messages) ? request->messages : -1};
	struct curl_slist *headers = make_headers(request->headers);

	if (request->headers && *request->headers && !headers) {
		return CURLE_OUT_OF_MEMORY;
	}

	/* Without this, libcurl changes the action for SIGPIPE, which belongs to the whole process */

	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_URL, url);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "ocre");
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_data);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, transfer);
	curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, check_header);
	curl_easy_setopt(curl, CURLOPT_HEADERDATA, transfer);
	curl_easy_setopt(curl, CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, reason);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, request->status ? 0L : 1L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, request->keep_redirection ? 0L : 1L);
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

	rc = rc == CURLE_OK ? set_certificates(transfer) : rc;

	if (rc == CURLE_OK) {
		rc = curl_easy_perform(curl);

		if (progress.shown) {
			write_progress(request->messages, "\n");
		}
	}

	/* The handle must not use it again */

	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, NULL);
	curl_slist_free_all(headers);

	return rc;
}

/* What ocre_platform_download() returns */
static int get_result(CURLcode rc)
{
	if (rc != CURLE_OK && interrupted) {
		return OCRE_PLATFORM_DOWNLOAD_CANCELED;
	}

	switch (rc) {
		case CURLE_OK:
			return 0;
		case CURLE_OPERATION_TIMEDOUT:
			return OCRE_PLATFORM_DOWNLOAD_TOO_SLOW;
		case CURLE_GOT_NOTHING:
		case CURLE_PARTIAL_FILE:
		case CURLE_RECV_ERROR:
		case CURLE_SEND_ERROR:
		case CURLE_HTTP2:
		case CURLE_HTTP2_STREAM:
			return OCRE_PLATFORM_DOWNLOAD_LOST;
		default:
			return -1;
	}
}

static int download(CURL *curl, const struct ocre_platform_request *request, char *reason)
{
	struct transfer transfer = {.curl = curl, .request = request};

	/* This forgets the options of the last download, but not its connection */

	curl_easy_reset(curl);

	CURLcode rc = perform(&transfer, reason);

	/* libcurl only fails if the status is an error. But a redirection without a new URL has no file either, only a
	 * text that explains it.
	 */

	const int status = get_status(curl);
	const bool answered = rc == CURLE_OK || rc == CURLE_HTTP_RETURNED_ERROR;
	const char *location = NULL;
	long proxy_status = 0;

	/* With https, the proxy has its own answer. This one is zero without a proxy. */

	curl_easy_getinfo(curl, CURLINFO_HTTP_CONNECTCODE, &proxy_status);

	if (rc != CURLE_OK && interrupted) {
		strcpy(reason, "Interrupted");
	} else if (rc != CURLE_OK && proxy_status && proxy_status / 100 != 2) {
		explain_proxy(curl, proxy_status, reason);
	} else if (answered && status == PROXY_STATUS_LOGIN && is_from_proxy(curl)) {
		explain_proxy(curl, status, reason);
		rc = CURLE_HTTP_RETURNED_ERROR;
	} else if (answered && status != 200 && !request->status) {
		snprintf(reason, REASON_SIZE, ERROR_STATUS, status);
		rc = CURLE_HTTP_RETURNED_ERROR;
	} else if (rc != CURLE_OK) {
		explain_error(curl, rc, !strncasecmp(request->url, "https:", strlen("https:")), reason);
	} else if (has_file(request, status) && can_be_incomplete(curl, transfer.has_chunks)) {
		strcpy(reason, ERROR_UNKNOWN_LENGTH);
		rc = CURLE_PARTIAL_FILE;
	} else if (request->keep_redirection && request->header &&
		   !curl_easy_getinfo(curl, CURLINFO_REDIRECT_URL, &location) && location) {
		request->header(request->arg, "Location", location);
	}

	free(transfer.certificates);

	return get_result(rc);
}

/* Writing to a closed connection must not end the process. So this signal waits, but only in this thread. */
struct sigpipe {
	sigset_t old_mask;
	bool pending; /* It was already there, and is not from the download */
};

static void block_sigpipe(struct sigpipe *sigpipe)
{
	sigset_t signals;

	sigpending(&signals);
	sigpipe->pending = sigismember(&signals, SIGPIPE);
	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &signals, &sigpipe->old_mask);
}

static void unblock_sigpipe(const struct sigpipe *sigpipe)
{
	const struct timespec now = {0};
	sigset_t signals;

	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);

	while (!sigpipe->pending && sigtimedwait(&signals, NULL, &now) < 0 && errno == EINTR) {
	}

	pthread_sigmask(SIG_SETMASK, &sigpipe->old_mask, NULL);
}

/* If the user presses Ctrl-C, the temporary file must still be removed. So the signal only cancels the download. */
static void take_signals(void)
{
	const struct sigaction action = {.sa_handler = handle_signal};

	pthread_mutex_lock(&signals_mutex);

	if (!open_downloads++) {
		interrupted = 0;

		sigaction(SIGINT, &action, &old_int);

		/* A shell that starts a program in the background can tell it to ignore Ctrl-C */

		if (old_int.sa_handler == SIG_IGN) {
			sigaction(SIGINT, &old_int, NULL);
		}

		/* Also if it is ignored. A process of the daemon does this, but it cancels its download with it. */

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

	if (!--open_downloads) {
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

static void clean_libcurl(void)
{
	pthread_mutex_lock(&libcurl_mutex);
	curl_global_cleanup();
	pthread_mutex_unlock(&libcurl_mutex);
}

struct ocre_platform_downloads *ocre_platform_downloads_open(struct ocre_error *error)
{
	struct ocre_platform_downloads *downloads = calloc(1, sizeof(*downloads));

	if (!downloads) {
		ocre_error_set(error, OCRE_ERROR_FAILED, ERROR_NO_MEMORY);
		return NULL;
	}

	/* Some versions of libcurl do not allow two threads to do this at the same time */

	pthread_mutex_lock(&libcurl_mutex);
	const bool initialized = !curl_global_init(CURL_GLOBAL_DEFAULT);
	pthread_mutex_unlock(&libcurl_mutex);

	if (initialized) {
		downloads->curl = curl_easy_init();

		if (downloads->curl) {
			take_signals();
			return downloads;
		}

		clean_libcurl();
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize libcurl");
	free(downloads);

	return NULL;
}

int ocre_platform_download(struct ocre_platform_downloads *downloads, const struct ocre_platform_request *request,
			   struct ocre_error *error)
{
	char reason[REASON_SIZE] = "";

	if (request->status) {
		*request->status = 0;
	}

	struct sigpipe sigpipe;

	block_sigpipe(&sigpipe);

	const int ret = download(downloads->curl, request, reason);

	unblock_sigpipe(&sigpipe);

	if (ret) {
		/* If it was write(), the reason is already there, and stays */

		ocre_error_set(error, OCRE_ERROR_FAILED, "%s", reason);
	}

	return ret;
}

void ocre_platform_downloads_close(struct ocre_platform_downloads *downloads)
{
	if (!downloads) {
		return;
	}

	struct sigpipe sigpipe;

	block_sigpipe(&sigpipe);
	curl_easy_cleanup(downloads->curl);
	unblock_sigpipe(&sigpipe);
	clean_libcurl();
	free(downloads);
	give_signals();
}
