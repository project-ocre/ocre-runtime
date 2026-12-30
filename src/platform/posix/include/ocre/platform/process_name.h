/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_PROCESS_NAME_H
#define OCRE_PLATFORM_PROCESS_NAME_H

/**
 * @file
 * @brief The name of a process, for the user who looks at the list of all of them
 *
 * This is only for the programs on Linux, which have several processes.
 */

/**
 * @brief Make it possible to change the name later. To be called once, at the beginning of main().
 *
 * The name takes the place of the arguments and of the environment in the memory, so they are copied. Pointers to the
 * old ones, for example from getenv(), are not valid anymore.
 *
 * @return The arguments to use from now on. If there is not enough memory, the old ones, and only the short name can be
 * changed.
 */
char **ocre_platform_keep_arguments(int argc, char **argv);

/**
 * @brief Change the name of this process
 *
 * Every user of the computer can see it. So it must not have anything that could be a secret, such as an argument or a
 * variable of a container.
 *
 * @param short_name For ps -e, top and pkill. 15 characters at most.
 * @param format For ps -ef, as in printf(). What is too long is cut off.
 */
void ocre_platform_set_process_name(const char *short_name, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

#endif /* OCRE_PLATFORM_PROCESS_NAME_H */
