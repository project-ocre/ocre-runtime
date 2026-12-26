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

/* If the system crashes, this file is still there, and the next download replaces it. So there is never more than one.
 * The name of an image cannot begin with a dot.
 */
#define TEMPORARY_NAME ".download"

/* dprintf() of the simulator of Zephyr does not write to the files of Zephyr */
static void message(int fd, const char *format, ...)
{
	char text[128];
	va_list args;

	va_start(args, format);
	int len = vsnprintf(text, sizeof(text), format, args);
	va_end(args);

	if (len > 0) {
		write(fd, text, len < (int)sizeof(text) ? len : (int)sizeof(text) - 1);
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
			int (*download)(const char *url, const char *path, int messages))
{
	static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
	int rc = -1;

	if (pthread_mutex_trylock(&mutex)) {
		message(messages, "Another download is still running\n");
		return -1;
	}

	const char *name = strrchr(filepath, '/');
	const size_t directory_len = name ? name + 1 - filepath : 0;

	char *temporary = malloc(directory_len + sizeof(TEMPORARY_NAME));
	if (!temporary) {
		message(messages, "Failed to allocate memory for the path of the file\n");
		goto finish;
	}

	memcpy(temporary, filepath, directory_len);
	strcpy(temporary + directory_len, TEMPORARY_NAME);

	/* The final name only exists after the download is complete */

	rc = download(url, temporary, messages);
	if (!rc && rename(temporary, filepath)) {
		message(messages, "Failed to create file '%.80s': errno=%d\n", filepath, errno);
		unlink(temporary);
		rc = -1;
	}

	free(temporary);

finish:
	pthread_mutex_unlock(&mutex);

	return rc;
}

#ifdef CONFIG_OCRE_DOWNLOAD_HTTPS
#include <mbedtls/x509_crt.h>

/* Tell why Mbed TLS did not accept the certificate of the server. False if these flags do not say it. */
static bool explain_certificate(uint32_t problems, const char *hostname, int messages)
{
	if (problems & MBEDTLS_X509_BADCERT_NOT_TRUSTED) {
		message(messages, "The certificate of '%.64s' is not trusted\n", hostname);
	} else if (problems & MBEDTLS_X509_BADCERT_CN_MISMATCH) {
		message(messages, "The certificate of the server is not for '%.64s'\n", hostname);
	} else if (problems & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE)) {
		message(messages, "The certificate of '%.64s' has expired, or is not valid yet\n", hostname);
	} else if (problems) {
		message(messages, "The certificate of '%.64s' is not accepted: 0x%x\n", hostname,
			(unsigned int)problems);
	}

	return problems;
}
#endif

#endif /* OCRE_PLATFORM_COMMON_DOWNLOAD_H */
