/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>

#include <ocre/platform/config.h>

/**
 * @file
 * @brief The messages of Ocre, with the names that Zephyr has for them. On Linux and NuttX, they go to stderr.
 */

/** Set the name of the module, for the messages of this file. The level is ignored. */
#define LOG_MODULE_REGISTER(module, ...) static const char *const __ocre_log_module = #module

/** The same. On Zephyr, this is for a module that another file has registered. */
#define LOG_MODULE_DECLARE(module, ...)	 static const char *const __ocre_log_module = #module

/** Which messages are shown: 1 for the errors, 2 also for the warnings, 3 for the information, and 4 for debugging */
extern int __ocre_log_level;

/** Show an error, as with printf(). It gets a new line at its end. */
#if CONFIG_OCRE_LOG_LEVEL >= 1
#define LOG_ERR(fmt, ...)                                                                                              \
	do {                                                                                                           \
		if (__ocre_log_level >= 1)                                                                             \
			fprintf(stderr, "<err> %s: " fmt "\n", __ocre_log_module, ##__VA_ARGS__);                      \
	} while (0)
#else
#define LOG_ERR(fmt, ...)                                                                                              \
	do {                                                                                                           \
	} while (0)
#endif

/** Show a warning. Check LOG_ERR(). */
#if CONFIG_OCRE_LOG_LEVEL >= 2
#define LOG_WRN(fmt, ...)                                                                                              \
	do {                                                                                                           \
		if (__ocre_log_level >= 2)                                                                             \
			fprintf(stderr, "<wrn> %s: " fmt "\n", __ocre_log_module, ##__VA_ARGS__);                      \
	} while (0)
#else
#define LOG_WRN(fmt, ...)                                                                                              \
	do {                                                                                                           \
	} while (0)
#endif

/** Show information. Check LOG_ERR(). */
#if CONFIG_OCRE_LOG_LEVEL >= 3
#define LOG_INF(fmt, ...)                                                                                              \
	do {                                                                                                           \
		if (__ocre_log_level >= 3)                                                                             \
			fprintf(stderr, "<inf> %s: " fmt "\n", __ocre_log_module, ##__VA_ARGS__);                      \
	} while (0)
#else
#define LOG_INF(fmt, ...)                                                                                              \
	do {                                                                                                           \
	} while (0)
#endif

/** Show a message for debugging. Check LOG_ERR(). */
#if CONFIG_OCRE_LOG_LEVEL >= 4
#define LOG_DBG(fmt, ...)                                                                                              \
	do {                                                                                                           \
		if (__ocre_log_level >= 4)                                                                             \
			fprintf(stderr, "<dbg> %s: " fmt "\n", __ocre_log_module, ##__VA_ARGS__);                      \
	} while (0)
#else
#define LOG_DBG(fmt, ...)                                                                                              \
	do {                                                                                                           \
	} while (0)
#endif
