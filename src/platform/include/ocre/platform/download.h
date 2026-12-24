/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_DOWNLOAD_H
#define OCRE_PLATFORM_DOWNLOAD_H

/**
 * @brief Download a file
 *
 * If it fails, there is no file.
 *
 * @param url Zephyr only supports http, Linux also https
 * @param filepath Path of the file to create
 * @param messages File descriptor for the reason of a failure, and for the progress if it is a terminal
 *
 * @return 0 on success, negative on failure
 */
int ocre_platform_download_file(const char *url, const char *filepath, int messages);

#endif /* OCRE_PLATFORM_DOWNLOAD_H */
