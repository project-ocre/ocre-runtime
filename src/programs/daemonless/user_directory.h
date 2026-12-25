/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_USER_DIRECTORY_H
#define OCRE_USER_DIRECTORY_H

/**
 * @brief Get the default working directory of the user, and create it if needed, together with its parents
 *
 * It is $XDG_DATA_HOME/ocre, or ~/.local/share/ocre, also for root. What is created is only for this user.
 *
 * A program such as sudo can give the environment of another user to root. Then root must not create files there, so
 * the home directory of root is used.
 *
 * @return The path, to be freed by the caller. NULL on failure, after telling the user.
 */
char *ocre_user_directory_create(void);

#endif /* OCRE_USER_DIRECTORY_H */
