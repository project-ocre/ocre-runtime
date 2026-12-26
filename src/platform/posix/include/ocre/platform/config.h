/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_POSIX_H
#define OCRE_PLATFORM_POSIX_H

#include <unistd.h>

/* In the build directory. The packages of the distributions set another one. */
#ifndef CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY
#define CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY "src/ocre/var/lib/ocre"
#endif

#define CONFIG_OCRE_WAMR_INTERPRETER		1
#define CONFIG_OCRE_WAMR_AOT			1
#define CONFIG_OCRE_API				1
#define CONFIG_OCRE_TIMER			1
#define CONFIG_OCRE_MAX_TIMERS			5
#define CONFIG_OCRE_LOG_LEVEL_DEFAULT		3
#define CONFIG_OCRE_LOG_LEVEL			4
#define CONFIG_OCRE_NETWORKING			1
#define CONFIG_OCRE_FILESYSTEM			1
#define CONFIG_OCRE_CONTAINER_MESSAGING		1
#define CONFIG_OCRE_MESSAGING_MAX_SUBSCRIPTIONS 32
#define CONFIG_OCRE_SHARED_HEAP			1
#define CONFIG_OCRE_SHARED_HEAP_BUF_VIRTUAL	1
#define CONFIG_OCRE_SHARED_HEAP_BUF_SIZE	131072
#define CONFIG_OCRE_WAMR_LOG_LEVEL		2
#define CONFIG_OCRE_VFS				1
#define CONFIG_OCRE_VFS_MAX_FILES		256
#define CONFIG_OCRE_VFS_NULL			1
#define CONFIG_OCRE_VFS_TIMER			1
#define CONFIG_OCRE_VFS_TCP_CLIENT		1
#define CONFIG_OCRE_VFS_BIND			1
#define CONFIG_OCRE_VFS_MESSAGES		1
#define CONFIG_OCRE_VFS_MESSAGES_SIZE		1024
#define CONFIG_OCRE_VFS_MESSAGES_QUEUE		16
#define CONFIG_OCRE_VFS_STREAM			1
#define CONFIG_OCRE_VFS_PIPE			1
#define CONFIG_OCRE_VFS_STREAM_SIZE		1024
#define CONFIG_OCRE_VFS_STREAM_QUEUE		4

/* How much of the output of each container is kept. It can be set in the build. Without logs, it is 0. */
#ifndef CONFIG_OCRE_CONTAINER_LOG_SIZE
#define CONFIG_OCRE_CONTAINER_LOG_SIZE (1024 * 1024)
#endif

/* Stack of the thread of each container. WAMR writes to all of it when the container starts, so all of it is really
 * used, and the usual default of 8 MB is a waste.
 *
 * The code of the container does not need it if it is interpreted, but the functions of the host that it calls do. The
 * deepest one is the resolution of a name with the mDNS plugin of the C library: 97 KB, or 159 KB in a debug build. The
 * containers that are compiled ahead of time also have their own calls in it.
 *
 * The last pages cannot be used: WAMR protects 3 to detect when the stack is full, and the C library another one.
 */
#define CONFIG_OCRE_CONTAINER_STACK_SIZE (256 * 1024 + 4 * (size_t)sysconf(_SC_PAGESIZE))

#endif /* OCRE_PLATFORM_POSIX_H */
