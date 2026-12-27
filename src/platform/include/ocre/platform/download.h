/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_DOWNLOAD_H
#define OCRE_PLATFORM_DOWNLOAD_H

struct ocre_error;

/** How many redirections to other URLs are followed */
#define OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS 10

/** How long the server can send nothing, or less than one byte per second, before the download fails, in seconds */
#define OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS	60

/**
 * @brief Download a file
 *
 * If it fails, there is no file. Redirections are followed, but if the URL has https, never to http.
 *
 * The complete download has no time limit. It fails when the server sends nothing, or less than one byte per second,
 * for OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS. This is also the time to connect on Linux, and on NuttX with http. For
 * the others, the system decides it: CONFIG_NET_SOCKETS_CONNECT_TIMEOUT and CONFIG_NET_SOCKETS_TLS_CONNECT_TIMEOUT on
 * Zephyr.
 *
 * On Linux, SIGINT and SIGTERM cancel all the downloads of the process: they have their own handlers until the last one
 * returns, and then the process gets the signal as without a download. On Zephyr and NuttX, a second download fails
 * while one is running.
 *
 * @param url http or https. On Zephyr and NuttX, https needs CONFIG_OCRE_DOWNLOAD_HTTPS.
 * @param filepath Path of the file to create
 * @param messages File descriptor for the progress, if it is a terminal. Only on Linux
 * @param error Why it failed, without the URL. Check ocre_error_set()
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_download_file(const char *url, const char *filepath, int messages, struct ocre_error *error);

#endif /* OCRE_PLATFORM_DOWNLOAD_H */
