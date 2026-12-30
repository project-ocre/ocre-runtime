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
#include <sys/types.h>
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

/** What is being downloaded. There is only one download at a time. */
static const struct ocre_platform_request *wanted;

/** There is nothing to remember, but the interface needs an object */
struct ocre_platform_downloads {
	/** Who downloads now, or 0. On NuttX, a program that was killed cannot take it back, but the next one can. */
	pid_t program;
};

/** The object */
static struct ocre_platform_downloads only_one;

/** @brief Check ocre/platform/download.h. It fails while another download is open. */
struct ocre_platform_downloads *ocre_platform_downloads_open(struct ocre_error *error)
{
	const pid_t program = getpid();
	pid_t other = __atomic_load_n(&only_one.program, __ATOMIC_ACQUIRE);

	if (other == program || !__atomic_compare_exchange_n(&only_one.program, &other, program, false,
							     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Another download is still running");
		return NULL;
	}

	return &only_one;
}

/** @brief Check ocre/platform/download.h */
void ocre_platform_downloads_close(struct ocre_platform_downloads *downloads)
{
	if (downloads) {
		__atomic_store_n(&downloads->program, 0, __ATOMIC_RELEASE);
	}
}

/**
 * @brief Download with the function of the system
 *
 * @param request What to download. It is in "wanted" while the function runs.
 * @param error Why it failed. This is what fail() has set, or write(). Check ocre_error_set().
 * @param download The function of the system. If it fails, it calls fail().
 *
 * @return The same as ocre_platform_download()
 */
static int download_one(const struct ocre_platform_request *request, struct ocre_error *error,
			int (*download)(const char *url))
{
	reason[0] = '\0';
	wanted = request;

	if (wanted->status) {
		*wanted->status = 0;
	}

	const int rc = download(wanted->url);

	if (!rc) {
		return 0;
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "%s", reason);

	/* The systems have many places where they find this out, and one text for each problem */

	return !strcmp(reason, ERROR_ANSWER)	 ? OCRE_PLATFORM_DOWNLOAD_LOST
	       : !strcmp(reason, ERROR_TOO_SLOW) ? OCRE_PLATFORM_DOWNLOAD_TOO_SLOW
						 : -1;
}

/** @brief Tell if this answer has the file, or a part of it. Any other one has a text that explains it. */
static bool has_file(int status)
{
	return status == 200 || (wanted->status && status == 206);
}

/** @brief Give data to who wants it. Returns 0 to go on. Otherwise, it has already told why, but not in fail(). */
static int write_output(const void *data, size_t size)
{
	const int rc = wanted->write(wanted->arg, data, size);

	if (rc) {
		fail(ERROR_WRITE);
	}

	return rc;
}

/** A URL without a path is for the first page of the server. There must be room for one more character. */
static void add_missing_path(char *url)
{
	char *path = strstr(url, "://");

	if (path) {
		path += strlen("://");
		path += strcspn(path, "/?");

		if (*path != '/') {
			memmove(path + 1, path, strlen(path) + 1);
			*path = '/';
		}
	}
}

/**
 * @brief Make a complete URL from a Location header, which can leave out the parts that do not change
 *
 * @param url The current URL. It has at least a path.
 * @param location The header. This removes what is only for a browser.
 *
 * @return The URL, to be freed, or NULL if there is not enough memory
 */
static char *resolve_location(const char *url, char *location)
{
	const char *host = strstr(url, "://") + strlen("://");
	const size_t root = host - url + strcspn(host, "/");
	size_t keep;

	/* This is only for the browser */

	location[strcspn(location, "#")] = '\0';

	if (location[strcspn(location, ":/?")] == ':') {
		keep = 0;
	} else if (!strncmp(location, "//", strlen("//"))) {
		keep = host - url - strlen("//");
	} else if (*location == '/') {
		keep = root;
	} else {
		keep = strcspn(url, "?#");

		if (*location != '?') {
			/* From the directory of the current file */

			while (url[keep - 1] != '/') {
				keep--;
			}

			while (*location == '.') {
				if (!strncmp(location, "./", strlen("./"))) {
					location += strlen("./");
				} else if (!strncmp(location, "../", strlen("../"))) {
					location += strlen("../");

					while (keep > root + 1 && url[--keep - 1] != '/') {
					}
				} else {
					break;
				}
			}
		}
	}

	char *result = malloc(keep + strlen(location) + 2);
	if (result) {
		memcpy(result, url, keep);
		strcpy(result + keep, location);
		add_missing_path(result);
	}

	return result;
}

/** @brief Tell to where the server redirects. Returns 0 on success. Otherwise this calls fail(), and returns -1. */
static int tell_location(const char *url, char *location)
{
	char *complete = resolve_location(url, location);

	if (!complete) {
		fail(ERROR_NO_MEMORY);
		return -1;
	}

	if (wanted->header) {
		wanted->header(wanted->arg, "Location", complete);
	}

	free(complete);

	return 0;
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
