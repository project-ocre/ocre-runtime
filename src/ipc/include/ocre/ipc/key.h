/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_KEY_H
#define OCRE_IPC_KEY_H

#include <ocre/error.h>
#include <ocre/platform/tls.h>

/**
 * @brief Read a key from a file
 *
 * Each line of the file is NAME:KEY, where the key has 64 hexadecimal digits. Empty lines, and the ones that begin with
 * #, are ignored. On systems with users, nobody else may be able to read the file.
 *
 * All the lines have to be valid, so a mistake is noticed at once. No error tells what is in the file.
 *
 * @param path The file
 * @param name The name of the key. With NULL, there has to be only one key, and this is the one.
 * @param[out] key The key. NULL to only check the file. The caller has to remove it from the memory after using it.
 * @param error Why it failed. Check ocre_error_set().
 *
 * @return 0 on success, 1 if the file has no key with this name, and negative on failure
 */
int ocre_ipc_key_read(const char *path, const char *name, struct ocre_platform_tls_key *key, struct ocre_error *error);

/**
 * @brief Check that a file still has a key
 *
 * @param path The file
 * @param key The key, with its name, as ocre_ipc_key_read() has given it
 * @param error Why the file cannot be used. Check ocre_error_set().
 *
 * @return 0 if it is there, 1 if it is not there anymore or if it is another one now, and negative on failure
 */
int ocre_ipc_key_check(const char *path, const struct ocre_platform_tls_key *key, struct ocre_error *error);

/**
 * @brief Remove a key from the memory
 */
void ocre_ipc_key_clear(struct ocre_platform_tls_key *key);

#endif /* OCRE_IPC_KEY_H */
