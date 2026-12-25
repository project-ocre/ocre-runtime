/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_DOWNLOAD_H
#define OCRE_PLATFORM_DOWNLOAD_H

/** How many redirections to other URLs are followed */
#define OCRE_PLATFORM_DOWNLOAD_MAX_REDIRECTIONS 10

/**
 * @brief Download a file
 *
 * If it fails, there is no file. Redirections are followed, but if the URL has https, never to http.
 *
 * @param url http or https. On Zephyr, https needs CONFIG_OCRE_DOWNLOAD_HTTPS. NuttX only supports http, and only
 * follows a redirection if it has the complete URL.
 * @param filepath Path of the file to create
 * @param messages File descriptor for the reason of a failure, and for the progress if it is a terminal
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_download_file(const char *url, const char *filepath, int messages);

#endif /* OCRE_PLATFORM_DOWNLOAD_H */
