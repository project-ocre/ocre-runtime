/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_REGISTRY_LOGIN_H
#define OCRE_REGISTRY_LOGIN_H

struct ocre_error;

/**
 * @file
 * @brief The users and passwords of the registries
 *
 * They are in the file `auth.json` of the working directory, in the format of Docker and Podman. On Linux, the files of
 * these two are read too.
 */

/**
 * @brief Find the user and the password for a registry
 *
 * A file that cannot be read has none, and the next one is used.
 *
 * @param workdir The working directory
 * @param host The registry, as in the name of an image
 * @param[out] problem Which file cannot be read, and why. It is only set if there is one. Can be NULL.
 *
 * @return USER:PASSWORD in base64, to be freed by the caller, or NULL if there is none
 */
char *ocre_registry_login_find(const char *workdir, const char *host, struct ocre_error *problem);

/** @brief Make the text that ocre_registry_login_find() returns. NULL if there is not enough memory */
char *ocre_registry_login_encode(const char *user, const char *password);

/**
 * @brief Save the user and the password for a registry, or remove them
 *
 * Only the owner can read the file. It has the logins of all the registries, so the caller has to make sure that nobody
 * else changes it at the same time.
 *
 * @param workdir The working directory
 * @param host The registry
 * @param login What ocre_registry_login_encode() returns, or NULL to remove it
 * @param error Why it failed. OCRE_ERROR_NOT_FOUND if there is nothing to remove. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_registry_login_save(const char *workdir, const char *host, const char *login, struct ocre_error *error);

#endif /* OCRE_REGISTRY_LOGIN_H */
