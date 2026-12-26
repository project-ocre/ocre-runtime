/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_EMPTY_INPUT_H
#define OCRE_PLATFORM_EMPTY_INPUT_H

/**
 * @brief Get a file descriptor to read from that is always at its end
 *
 * A detached container has it as its input. It must not be the standard input of the application if there can ever be
 * something to read.
 *
 * @return The file descriptor, or -1 on error. It has to be closed with ocre_platform_close_empty_input().
 */
int ocre_platform_open_empty_input(void);

/**
 * @brief Close the file descriptor of ocre_platform_open_empty_input()
 *
 * @param fd The file descriptor
 */
void ocre_platform_close_empty_input(int fd);

#endif /* OCRE_PLATFORM_EMPTY_INPUT_H */
