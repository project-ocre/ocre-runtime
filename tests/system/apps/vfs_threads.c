/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used by vfs.c of the system tests, with threads. /dev/tick=timer.
 *
 * The exit code is 0 on success. Otherwise, the standard error has the line of the check that failed. At the end, a
 * thread is still reading, and another one is in poll() with stdin: they must not prevent the exit.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

#define CHECK(condition)                                                                                               \
	do {                                                                                                           \
		if (!(condition)) {                                                                                    \
			fprintf(stderr, "line %d: %s (errno %d)\n", __LINE__, #condition, errno);                      \
			return 1;                                                                                      \
		}                                                                                                      \
	} while (0)

struct reader {
	int fd;
	ssize_t result;
	int error;
};

static void *read_thread(void *arg)
{
	struct reader *reader = arg;
	char buffer[16];

	reader->result = read(reader->fd, buffer, sizeof(buffer));
	reader->error = errno;

	return NULL;
}

static void *poll_thread(void *arg)
{
	struct pollfd pfds[] = {{.fd = 0, .events = POLLIN}, {.fd = *(int *)arg, .events = POLLIN}};

	poll(pfds, 2, -1);

	return NULL;
}

int main(void)
{
	static struct reader reader, last;
	pthread_t thread;

	/* Another thread changes the time while the first one is waiting */

	reader.fd = open("/dev/tick", O_RDWR);
	CHECK(reader.fd >= 0);
	CHECK(write(reader.fd, "once 3600000", 12) == 12);
	CHECK(!pthread_create(&thread, NULL, read_thread, &reader));
	usleep(100000);
	CHECK(write(reader.fd, "once 50", 7) == 7);
	CHECK(!pthread_join(thread, NULL));
	CHECK(reader.result == 2);

	/* Closing the file wakes up the thread */

	CHECK(write(reader.fd, "once 3600000", 12) == 12);
	CHECK(!pthread_create(&thread, NULL, read_thread, &reader));
	usleep(100000);
	CHECK(!close(reader.fd));
	CHECK(!pthread_join(thread, NULL));
	CHECK(reader.result == -1 && reader.error == EBADF);

	last.fd = open("/dev/tick", O_RDWR);
	CHECK(last.fd >= 0);
	CHECK(write(last.fd, "once 3600000", 12) == 12);
	CHECK(!pthread_create(&thread, NULL, read_thread, &last));
	CHECK(!pthread_create(&thread, NULL, poll_thread, &last.fd));
	usleep(100000);

	/* As exit(0), but the runtime engine only sees that _start has returned */

	return 0;
}
