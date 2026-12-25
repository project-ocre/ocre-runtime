/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used by vfs.c of the system tests. A second thread changes the memory of the arguments while the host uses
 * them. The host must not read them twice, because it only checked them once.
 *
 * /data is a mounted directory of the host, with "data" and "sub/inner", which contain "host". There is a null driver
 * on /data/data, so nobody can see that content, and another one on /data/sub/null.
 *
 * Argument: "path" or "descriptor". The exit code is 0 if nothing bad happened in one second.
 */

#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <wasi/api.h>

/* The first directory is /data */

#define DATA_FD 3

/* The function of the C library calculates the length of the path itself */

__attribute__((import_module("wasi_snapshot_preview1"), import_name("path_open"))) int32_t
open_raw(int32_t fd, int32_t dirflags, const volatile char *path, uint32_t len, int32_t oflags, uint64_t base,
	 uint64_t inheriting, int32_t fdflags, atomic_int *opened);

static atomic_bool stop;
static volatile char path[] = "data";
static atomic_int written = -1;
static atomic_int taken = -1;

static bool is_over(void)
{
	static time_t end_s;
	static long end_ns;
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	if (!end_s) {
		end_s = now.tv_sec + 1;
		end_ns = now.tv_nsec;
	}

	return now.tv_sec > end_s || (now.tv_sec == end_s && now.tv_nsec >= end_ns);
}

/* "data" is hidden, and "dat0" does not exist. The host could check one of them, and open the other one. */

static void *change_path(void *arg)
{
	(void)arg;

	while (!stop) {
		path[3] = '0';
		path[3] = 'a';
	}

	return NULL;
}

static int try_path(void)
{
	while (!is_over()) {
		char content[8];
		atomic_int fd = -1;

		if (open_raw(DATA_FD, 0, path, 4, 0, __WASI_RIGHTS_FD_READ, 0, 0, &fd)) {
			continue;
		}

		if (read(fd, content, sizeof(content)) != 0) {
			return 1;
		}

		close(fd);
	}

	return 0;
}

/* Replaces the number that the host has written by the one of /data */

static void *change_descriptor(void *arg)
{
	(void)arg;

	while (!stop) {
		if (written > DATA_FD) {
			taken = atomic_exchange(&written, DATA_FD);
		}
	}

	return NULL;
}

static int try_descriptor(void)
{
	while (!is_over()) {
		taken = -1;
		written = -1;

		if (open_raw(DATA_FD, 0, "sub", 3, __WASI_OFLAGS_DIRECTORY, 0, 0, 0, &written)) {
			return 2;
		}

		while (taken < 0) {
		}

		if (close(taken)) {
			return 3;
		}
	}

	/* If the host used the wrong number, it thinks that this one is still /data/sub, where "null" is a file */

	close(DATA_FD);

	atomic_int fd = -1;

	return open_raw(DATA_FD, 0, "null", 4, 0, __WASI_RIGHTS_FD_READ, 0, 0, &fd) ? 0 : 1;
}

int main(int argc, char **argv)
{
	const bool descriptor = argc > 1 && !strcmp(argv[1], "descriptor");
	pthread_t thread;

	if (pthread_create(&thread, NULL, descriptor ? change_descriptor : change_path, NULL)) {
		return 100;
	}

	const int result = descriptor ? try_descriptor() : try_path();

	stop = true;
	pthread_join(thread, NULL);

	return result;
}
