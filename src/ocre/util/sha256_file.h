/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef SHA256_FILE_H
#define SHA256_FILE_H

/** Size of a digest as a string, with the terminator */
#define OCRE_SHA256_SIZE 65

/**
 * Get the SHA-256 digest of a file
 *
 * @param path The path to the file
 * @param hash Where to write the 64 hexadecimal digits. The terminator is not written.
 * @return 0 on success, negative on error, also if the file is empty
 */
int ocre_util_sha256_file(const char *path, char *hash);

#endif /* SHA256_FILE_H */
