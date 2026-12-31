/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_POSIX_H
#define OCRE_PLATFORM_POSIX_H

#include <unistd.h>

/**
 * @file
 * @brief The options on Linux. The other systems have them in their Kconfig file, with a longer text for each one.
 */

/** In the build directory. The packages of the distributions set another one. */
#ifndef CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY
#define CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY "src/ocre/var/lib/ocre"
#endif

/** Where the user writes the settings of the registries, and the keys of the images to trust. The same. */
#ifndef CONFIG_OCRE_CONFIG_DIRECTORY
#define CONFIG_OCRE_CONFIG_DIRECTORY "src/ocre/etc/ocre"
#endif

#define CONFIG_OCRE_WAMR_AOT		 1 /**< Containers that are compiled ahead of time */
#define CONFIG_OCRE_LOG_LEVEL_DEFAULT	 3 /**< Where __ocre_log_level starts */
#define CONFIG_OCRE_LOG_LEVEL		 4 /**< The highest level that is in the program. Check __ocre_log_level. */
#define CONFIG_OCRE_NETWORKING		 1 /**< Sockets for the containers */
#define CONFIG_OCRE_FILESYSTEM		 1 /**< Directories of the host for the containers */
#define CONFIG_OCRE_SHARED_HEAP		 1 /**< The ocre:shared_heap capability */
#define CONFIG_OCRE_SHARED_HEAP_BUF_SIZE 131072 /**< Size of the shared heap in bytes */
#define CONFIG_OCRE_WAMR_LOG_LEVEL	 2    /**< Of the runtime engine: from 0 for fatal errors to 4 for everything */
#define CONFIG_OCRE_VFS			 1    /**< The virtual files */
#define CONFIG_OCRE_VFS_MAX_FILES	 256  /**< How many virtual files each container can have open */
#define CONFIG_OCRE_VFS_NULL		 1    /**< The driver 'null' */
#define CONFIG_OCRE_VFS_RANDOM		 1    /**< The driver 'random' */
#define CONFIG_OCRE_VFS_TIMER		 1    /**< The driver 'timer' */
#define CONFIG_OCRE_VFS_TIMERFD		 1    /**< The driver 'timerfd' */
#define CONFIG_OCRE_VFS_TCP_CLIENT	 1    /**< The driver 'tcp_client' */
#define CONFIG_OCRE_VFS_TCP_SERVER	 1    /**< The driver 'tcp_server' */
#define CONFIG_OCRE_VFS_NET		 1    /**< The driver 'net' */
#define CONFIG_OCRE_VFS_NET_UDP		 1    /**< UDP in the driver 'net' */
#define CONFIG_OCRE_VFS_NET_SOCKETS	 256  /**< Sockets for each virtual file for the network */
#define CONFIG_OCRE_VFS_NET_LOOKUPS	 4    /**< How many names each of them can look up at the same time */
#define CONFIG_OCRE_VFS_TCP_QUEUE	 128  /**< How many clients can wait for accept(), for each server */
#define CONFIG_OCRE_VFS_BIND		 1    /**< The driver 'bind' */
#define CONFIG_OCRE_VFS_MESSAGES	 1    /**< The driver 'messages' */
#define CONFIG_OCRE_VFS_MESSAGES_SIZE	 1024 /**< Maximum size of a message in bytes */
#define CONFIG_OCRE_VFS_MESSAGES_QUEUE	 16   /**< How many messages can wait for each reader */
#define CONFIG_OCRE_VFS_STREAM		 1    /**< The driver 'stream' */
#define CONFIG_OCRE_VFS_PIPE		 1    /**< The driver 'pipe' */
#define CONFIG_OCRE_VFS_STREAM_SIZE	 1024 /**< Maximum size of a packet of 'stream' and 'pipe' in bytes */
#define CONFIG_OCRE_VFS_STREAM_QUEUE	 4    /**< How many clients can wait for each server of 'stream' */
#define CONFIG_OCRE_IMAGE_MAX_FILES	 4096 /**< How many files an image can have */
#define CONFIG_OCRE_IMAGE_GZIP		 1    /**< Images that are compressed with gzip */
#define CONFIG_OCRE_SIGNATURE_P384	 1    /**< Signatures with keys of the type ECDSA P-384 */
#define CONFIG_OCRE_SIGNATURE_P521	 1    /**< Signatures with keys of the type ECDSA P-521 */

/** How many bytes of the output of each container are kept. It can be set in the build. Without logs, it is 0. */
#ifndef CONFIG_OCRE_CONTAINER_LOG_SIZE
#define CONFIG_OCRE_CONTAINER_LOG_SIZE (1024 * 1024)
#endif

/**
 * @brief Stack of the thread of each container, in bytes
 *
 * The runtime engine writes to all of it when the container starts, so all of it is really used, and the usual default
 * of 8 MB is a waste.
 *
 * The code of the container does not need it if it is interpreted, but the functions of the host that it calls do. The
 * deepest one is the resolution of a name with the mDNS plugin of the C library: 97 KB, or 159 KB in a debug build. The
 * containers that are compiled ahead of time also have their own calls in it.
 *
 * The last pages cannot be used: the runtime engine protects 3 to detect when the stack is full, and the C library
 * another one.
 */
#define CONFIG_OCRE_CONTAINER_STACK_SIZE   (256 * 1024 + 4 * (size_t)sysconf(_SC_PAGESIZE))

/**
 * @brief Stack of the interpreter for each thread of a container, in bytes
 *
 * The functions of an interpreted container have their variables and calls in it. 8 KB, as on the devices, is not
 * enough for some programs, for example ones in Rust that print formatted text.
 */
#define CONFIG_OCRE_INTERPRETER_STACK_SIZE (64 * 1024)

#endif /* OCRE_PLATFORM_POSIX_H */
