/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_DOWNLOAD_H
#define OCRE_PLATFORM_DOWNLOAD_H

#include <stddef.h>

struct ocre_error;

/** How many redirections to other URLs are followed */
#define OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS 10

/** How long the server can send nothing, or less than one byte per second, before the download fails, in seconds */
#define OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS	60

/**
 * @brief Takes the next data of a download
 *
 * It is only complete if ocre_platform_download() succeeds. An answer that only redirects or tells an error does not
 * come here.
 *
 * If the download fails, this is called a last time with NULL, to remove what is already stored. On Linux, this can be
 * the last chance: after that, the signal that canceled the download can end the process.
 *
 * @return 0 to go on. Otherwise the download fails, and the reason has to be in the error that the download got.
 */
typedef int (*ocre_platform_download_write)(void *arg, const void *data, size_t size);

/**
 * @brief Download a file, without storing it
 *
 * Redirections are followed, but if the URL has https, never to http.
 *
 * The complete download has no time limit. It fails when the server sends nothing, or less than one byte per second,
 * for OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS. This is also the time to connect on Linux, and on NuttX with http. For
 * the others, the system decides it: CONFIG_NET_SOCKETS_CONNECT_TIMEOUT and CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT on
 * Zephyr.
 *
 * On Linux, SIGINT and SIGTERM cancel all the downloads of the process: they have their own handlers until the last one
 * returns, and then the process gets the signal as without a download. On NuttX and Zephyr, a second download fails
 * while one is running.
 *
 * @param url http or https. On NuttX and Zephyr, https needs CONFIG_OCRE_DOWNLOAD_HTTPS.
 * @param write Called for each piece of the file, in the right order
 * @param arg For write()
 * @param messages File descriptor for the progress, if it is a terminal. Only on Linux
 * @param error Why it failed, without the URL. Check ocre_error_set()
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_download(const char *url, ocre_platform_download_write write, void *arg, int messages,
			   struct ocre_error *error);

#endif /* OCRE_PLATFORM_DOWNLOAD_H */
