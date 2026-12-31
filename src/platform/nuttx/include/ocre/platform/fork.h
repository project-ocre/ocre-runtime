/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_FORK_H
#define OCRE_PLATFORM_FORK_H

/**
 * @file
 * @brief What a process does when it makes a copy of itself with fork()
 */

/**
 * @brief Call functions for each fork(), as pthread_atfork()
 *
 * @param prepare Before it
 * @param parent After it, in the old process
 * @param child After it, in the new process
 *
 * On NuttX, this does nothing: all the programs have the same memory, so there is no copy that could be changed.
 *
 * @return 0 on success, or an error number
 */
static inline int ocre_platform_at_fork(void (*prepare)(void), void (*parent)(void), void (*child)(void))
{
	(void)prepare;
	(void)parent;
	(void)child;

	return 0;
}

#endif /* OCRE_PLATFORM_FORK_H */
