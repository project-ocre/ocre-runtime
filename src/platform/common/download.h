/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_COMMON_DOWNLOAD_H
#define OCRE_PLATFORM_COMMON_DOWNLOAD_H

/**
 * @file
 * @brief What the downloads of Zephyr and NuttX have in common, where all the users of a working directory are in one
 * program
 *
 * Only the file that has ocre_platform_download() includes this: the functions are static, so that the platform
 * has no more global names.
 */

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/platform/download.h>

#include "download_errors.h"

#ifndef CONFIG_OCRE_DOWNLOAD_HTTPS
#undef ERROR_SCHEMA
#define ERROR_SCHEMA ERROR_NO_HTTPS
#endif

/** Why the download has failed. It is empty as long as nobody knows. There is only one download at a time. */
static char reason[160];

/**
 * @brief Set the reason, as with printf()
 *
 * Only the first problem is the reason, and not what follows from it.
 */
static void fail(const char *format, ...)
{
	va_list args;

	if (reason[0]) {
		return;
	}

	va_start(args, format);
	vsnprintf(reason, sizeof(reason), format, args);
	va_end(args);
}

/** How much the server has sent in the current period. All zero at the beginning of a download. */
struct speed {
	time_t start;	 /**< 0 if there is no period yet */
	size_t received; /**< In bytes */
};

/**
 * @brief Check the speed, each time that something arrives
 *
 * This is also the limit of libcurl on Linux. With only a limit for each wait, a server that sends one byte from time
 * to time would keep the thread, and the only download, forever.
 *
 * @param speed The speed until now
 * @param received How many bytes have arrived
 *
 * @return True if there was less than one byte per second in a complete period
 */
static bool too_slow(struct speed *speed, size_t received)
{
	struct timespec now = {0};

	clock_gettime(CLOCK_MONOTONIC, &now);
	speed->received += received;

	if (speed->start && now.tv_sec - speed->start < OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS) {
		return false;
	}

	const bool slow = speed->start && speed->received < OCRE_PLATFORM_DOWNLOAD_TIMEOUT_SECONDS;

	*speed = (struct speed){.start = now.tv_sec};

	return slow;
}

/** Who gets the data. There is only one download at a time. */
static ocre_platform_download_write output;
static void *output_arg; /**< The first argument of output */

/**
 * @brief Download with the function of the system. Only one at a time.
 *
 * @param url The URL
 * @param write Who gets the data, with its argument. The function of the system calls write_output() for it.
 * @param error Why it failed. This is what fail() has set, or write(). Check ocre_error_set().
 * @param download The function of the system. If it fails, it calls fail().
 *
 * @return 0 on success, negative on failure, also if another download is running
 */
static int download_one(const char *url, ocre_platform_download_write write, void *arg, struct ocre_error *error,
			int (*download)(const char *url))
{
	static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

	if (pthread_mutex_trylock(&mutex)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Another download is still running");
		(void)write(arg, NULL, 0);
		return -1;
	}

	reason[0] = '\0';
	output = write;
	output_arg = arg;

	const int rc = download(url);

	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "%s", reason);
		(void)write(arg, NULL, 0);
	}

	pthread_mutex_unlock(&mutex);

	return rc ? -1 : 0;
}

/** @brief Give data to who wants it. Returns 0 to go on. Otherwise, it has already told why, but not in fail(). */
static int write_output(const void *data, size_t size)
{
	const int rc = output(output_arg, data, size);

	if (rc) {
		fail(ERROR_WRITE);
	}

	return rc;
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <mbedtls/x509_crt.h>

/**
 * @brief Tell why Mbed TLS did not accept the certificate of the server
 *
 * @param problems The flags of Mbed TLS
 * @param hostname The name of the server
 *
 * @return False if these flags do not say it. Then the reason is not set.
 */
static bool explain_certificate(uint32_t problems, const char *hostname)
{
	/* If there are several, the first one is the same as with OpenSSL */

	if (problems & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
		fail(ERROR_NOT_TRUSTED, hostname);
	} else if (problems & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) {
		fail(ERROR_EXPIRED, hostname);
	} else if (problems & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
		fail(ERROR_WRONG_NAME, hostname);
	} else if (problems) {
		fail("The certificate of '%.64s' is not accepted: 0x%x", hostname, (unsigned int)problems);
	}

	return problems;
}
#endif

#endif /* OCRE_PLATFORM_COMMON_DOWNLOAD_H */
