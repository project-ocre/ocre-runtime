/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_COMMON_DOWNLOAD_H
#define OCRE_PLATFORM_COMMON_DOWNLOAD_H

/* What the downloads of Zephyr and NuttX have in common, where all the users of a working directory are in one program.
 * Only the file that has ocre_platform_download_file() includes this: the functions are static, so that the platform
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

#include <ocre/platform/download.h>

#include "download_errors.h"

/* If the system crashes, this file is still there, and the next download replaces it. So there is never more than one.
 * The name of an image cannot begin with a dot.
 */
#define TEMPORARY_NAME ".download"

#ifndef CONFIG_OCRE_DOWNLOAD_HTTPS
#undef ERROR_SCHEMA
#define ERROR_SCHEMA ERROR_NO_HTTPS
#endif

/* Why the download has failed. It is empty as long as nobody knows. There is only one download at a time. */
static char reason[160];

/* Only the first problem is the reason, and not what follows from it */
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

static void explain(int messages, const char *url, const char *text)
{
	const char *const parts[] = {"Failed to download '", url, "': ", text, "\n"};

	/* dprintf() of the simulator of Zephyr does not write to the files of Zephyr */

	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		write(messages, parts[i], strlen(parts[i]));
	}
}

/* How much the server has sent in the current period */
struct speed {
	time_t start; /* 0 if there is no period yet */
	size_t received;
};

/* Call this each time that something arrives. True if there was less than one byte per second in a complete period:
 * this is also the limit of libcurl on Linux. With only a limit for each wait, a server that sends one byte from time
 * to time would keep the thread, and the only download, forever.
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

/* Download with the function of the system, which removes the file if it fails. Only one at a time. */
static int download_one(const char *url, const char *filepath, int messages,
			int (*download)(const char *url, const char *path))
{
	static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
	int rc = -1;

	if (pthread_mutex_trylock(&mutex)) {
		explain(messages, url, "Another download is still running");
		return -1;
	}

	reason[0] = '\0';

	const char *name = strrchr(filepath, '/');
	const size_t directory_len = name ? name + 1 - filepath : 0;

	char *temporary = malloc(directory_len + sizeof(TEMPORARY_NAME));
	if (!temporary) {
		fail(ERROR_NO_MEMORY);
		goto finish;
	}

	memcpy(temporary, filepath, directory_len);
	strcpy(temporary + directory_len, TEMPORARY_NAME);

	/* The final name only exists after the download is complete */

	rc = download(url, temporary);
	if (!rc && rename(temporary, filepath)) {
		fail(ERROR_CREATE_FILE, filepath, strerror(errno));
		unlink(temporary);
		rc = -1;
	}

	free(temporary);

finish:
	if (rc) {
		explain(messages, url, reason);
	}

	pthread_mutex_unlock(&mutex);

	return rc;
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <mbedtls/x509_crt.h>

/* Tell why Mbed TLS did not accept the certificate of the server. False if these flags do not say it. */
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
