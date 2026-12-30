/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_DOWNLOAD_H
#define OCRE_PLATFORM_DOWNLOAD_H

#include <stdbool.h>
#include <stddef.h>

struct ocre_error;

/** How many redirections to other URLs are followed */
#define OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS 10

/** How long the server can send nothing, or less than one byte per second, before the download fails, in seconds */
#define OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS	60

/** What ocre_platform_download() returns if a signal has canceled it. There is no reason to try it again. */
#define OCRE_PLATFORM_DOWNLOAD_CANCELED		-2

/** The same if the connection was lost, or the answer was not complete. The next try can work. */
#define OCRE_PLATFORM_DOWNLOAD_LOST		-3

/** The same after OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS */
#define OCRE_PLATFORM_DOWNLOAD_TOO_SLOW		-4

/** One or more downloads, one after the other */
struct ocre_platform_downloads;

/** What to download */
struct ocre_platform_request {
	const char *url; /**< http or https. On NuttX and Zephyr, https needs CONFIG_OCRE_DOWNLOAD_HTTPS. */

	/**
	 * More lines for the server, such as "Accept: text/plain". Ends with NULL. Can be NULL. A redirection is not
	 * followed with them if they have a password: use keep_redirection.
	 */
	const char *const *headers;

	/** Certificates in the PEM format that are also trusted, only for this download. Can be NULL. */
	const char *certificates;

	/**
	 * Do not follow a redirection. Then header() gets the complete new URL as "Location", also if the server has
	 * only sent a part of it.
	 */
	bool keep_redirection;

	/**
	 * Where to store the status of the answer, as soon as it is known. With this, every status is a success, and
	 * 0 means that there was no answer. If it is NULL, everything else than 200 is an error.
	 */
	int *status;

	/**
	 * Called for each piece of the file, in the right order, if the status is 200, or 206 for a part of a file. The
	 * file is only complete if the download succeeds. Returns 0 to go on. Otherwise the download fails, and the
	 * reason has to be in the error that the download got.
	 */
	int (*write)(void *arg, const void *data, size_t size);

	/** Called for each header of the answer. Can be NULL. The ones that are too long for NuttX are left out there.
	 */
	void (*header)(void *arg, const char *name, const char *value);

	void *arg;    /**< For write() and header() */
	int messages; /**< File descriptor for the progress, if it is a terminal. Only on Linux. Can be negative */
};

/**
 * @brief Prepare to download
 *
 * On Linux, SIGINT and SIGTERM cancel all the downloads of the process. They have their own handlers until the last
 * one is closed, and then the process gets the signal as without a download. So the caller can remove what is not
 * complete before. On NuttX and Zephyr, this fails while somebody else has one.
 *
 * @param error Why it failed. Check ocre_error_set()
 *
 * @return For the other functions, or NULL on failure. The same thread has to close it.
 */
struct ocre_platform_downloads *ocre_platform_downloads_open(struct ocre_error *error);

/**
 * @brief Download a file, without storing it
 *
 * Redirections are followed, but if the URL has https, never to http.
 *
 * The complete download has no time limit. It fails when the server sends nothing, or less than one byte per second,
 * for OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS. This is also the time to connect on Linux, and on NuttX with http. For
 * the others, the system decides it: CONFIG_NET_SOCKETS_CONNECT_TIMEOUT and CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT on
 * Zephyr. With https on Zephyr, each TLS record, of up to 16 KB, has to be complete within this time.
 *
 * @param downloads From ocre_platform_downloads_open(). On Linux, a connection is used again.
 * @param request What to download
 * @param error Why it failed, without the URL. Check ocre_error_set()
 *
 * @return 0 on success, negative on failure. Some failures have their own number: OCRE_PLATFORM_DOWNLOAD_CANCELED,
 * OCRE_PLATFORM_DOWNLOAD_LOST and OCRE_PLATFORM_DOWNLOAD_TOO_SLOW
 */
int ocre_platform_download(struct ocre_platform_downloads *downloads, const struct ocre_platform_request *request,
			   struct ocre_error *error);

/** @brief Finish the downloads. If they were canceled by a signal, the process gets it now. NULL does nothing. */
void ocre_platform_downloads_close(struct ocre_platform_downloads *downloads);

#endif /* OCRE_PLATFORM_DOWNLOAD_H */
