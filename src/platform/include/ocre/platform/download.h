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
 * If it fails, the reason is in the standard error, and there is no file.
 *
 * This is not supported on Linux yet, so it always fails there.
 *
 * @param url Only http is supported
 * @param filepath Path of the file to create
 *
 * @return 0 on success, negative on failure
 */
int ocre_download_file(const char *url, const char *filepath);

#endif /* OCRE_PLATFORM_DOWNLOAD_H */
