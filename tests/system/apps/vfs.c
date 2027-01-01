/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used by vfs.c of the system tests. It only uses the C library, like any program would.
 *
 * The first argument is the name of the test. The exit code is 0 on success. Otherwise, the standard error has the line
 * of the check that failed.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

#include <wasi/api.h>

#define CHECK(condition)                                                                                               \
	do {                                                                                                           \
		if (!(condition)) {                                                                                    \
			fprintf(stderr, "line %d: %s (errno %d)\n", __LINE__, #condition, errno);                      \
			return 1;                                                                                      \
		}                                                                                                      \
	} while (0)

#define FAILS(call, error) (errno = 0, (call) < 0 && errno == (error))

/* Only one, so that the container also fits in the memory of a small device */

static char large[2][65536];

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* How many times name is in the directory. type is the one of the entry. */

static int count_entries(const char *path, const char *name, int *type)
{
	DIR *dir = opendir(path);
	struct dirent *entry;
	int count = 0;

	if (!dir) {
		return -1;
	}

	while ((entry = readdir(dir))) {
		if (!strcmp(entry->d_name, name)) {
			count++;
			*type = entry->d_type;
		}
	}

	closedir(dir);

	return count;
}

static int check_timer_read(int fd, const char *expected)
{
	char buffer[32] = "";

	CHECK(read(fd, buffer, sizeof(buffer) - 1) == (ssize_t)strlen(expected));
	CHECK(!strcmp(buffer, expected));

	return 0;
}

/* /dev/null=null and /dev/sub/null=null */

static int test_list(void)
{
	struct stat st;
	int type = -1;

	CHECK(count_entries("/", "dev", &type) == 1 && type == DT_DIR);
	CHECK(count_entries("/dev", "null", &type) == 1 && type == DT_CHR);
	CHECK(count_entries("/dev", "sub", &type) == 1 && type == DT_DIR);
	CHECK(count_entries("/dev/sub", "null", &type) == 1 && type == DT_CHR);
	CHECK(count_entries("/dev/sub", "sub", &type) == 0);
	CHECK(count_entries("/dev/null", "x", &type) < 0 && errno == ENOTDIR);
	CHECK(count_entries("/missing", "x", &type) < 0 && errno == ENOENT);

	CHECK(!stat("/dev", &st) && S_ISDIR(st.st_mode));
	CHECK(!stat("/dev/null", &st) && S_ISCHR(st.st_mode));
	CHECK(!stat("/dev/sub/../null", &st) && S_ISCHR(st.st_mode));
	CHECK(FAILS(stat("/dev/missing", &st), ENOENT));
	CHECK(FAILS(stat("/dev/null/x", &st), ENOTDIR));

	/* Relative to a directory that is open */

	int dir = open("/dev", O_RDONLY | O_DIRECTORY);
	CHECK(dir >= 0);
	CHECK(!fstat(dir, &st) && S_ISDIR(st.st_mode));
	int fd = openat(dir, "sub/null", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(!close(fd));
	CHECK(FAILS(openat(dir, "missing", O_RDONLY), ENOENT));
	CHECK(!close(dir));

	/* These cannot be changed */

	CHECK(FAILS(unlink("/dev/null"), EBUSY));
	CHECK(FAILS(rmdir("/dev"), EBUSY));
	CHECK(FAILS(rename("/dev", "/other"), EBUSY));
	CHECK(FAILS(mkdir("/dev", 0777), EEXIST));
	CHECK(FAILS(open("/dev/null", O_WRONLY | O_CREAT | O_EXCL, 0666), EEXIST));
	CHECK(FAILS(open("/dev/null", O_RDONLY | O_DIRECTORY), ENOTDIR));

	/* The longest path has 4096 bytes after the directory that it is relative to, which is "/" here */

	const size_t longest = 4096;
	char *path = large[0];

	memset(path, '/', longest + 2);
	memcpy(path + 1, "dev", 3);
	strcpy(path + longest - 3, "null");
	CHECK(strlen(path + 1) == longest);
	CHECK(!stat(path, &st) && S_ISCHR(st.st_mode));

	path[longest - 3] = '/';
	strcpy(path + longest - 2, "null");
	CHECK(FAILS(stat(path, &st), ENAMETOOLONG));
	CHECK(FAILS(open(path, O_RDONLY), ENAMETOOLONG));

	return 0;
}

static int test_null(void)
{
	char buffer[16];
	struct stat st;

	int fd = open("/dev/null", O_RDWR);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(write(fd, "hello", 5) == 5);
	CHECK(FAILS(lseek(fd, 0, SEEK_SET), ESPIPE));
	CHECK(!isatty(fd));
	CHECK(!fstat(fd, &st) && S_ISCHR(st.st_mode));
	CHECK(!close(fd));
	CHECK(FAILS(close(fd), EBADF));
	CHECK(FAILS(write(fd, "x", 1), EBADF));

	fd = open("/dev/null", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(FAILS(write(fd, "x", 1), EBADF));
	CHECK(!close(fd));

	/* With the buffers of the C library */

	FILE *file = fopen("/dev/null", "w");
	CHECK(file);
	CHECK(fprintf(file, "%s %d\n", "hello", 1) == 8);
	CHECK(!fclose(file));

	file = fopen("/dev/null", "r");
	CHECK(file);
	CHECK(fgetc(file) == EOF && feof(file));
	CHECK(!fclose(file));

	/* All the files are different, and they can be opened many times */

	for (int i = 0; i < 2000; i++) {
		fd = open("/dev/null", O_RDWR);
		CHECK(fd >= 0);
		CHECK(!close(fd));
	}

	return 0;
}

/* /dev/tick=timer, /dev/every=timer,every=30 and /dev/after=timer,every=30s,after=20ms */

static int test_timer(void)
{
	int fd = open("/dev/tick", O_RDWR);
	CHECK(fd >= 0);

	/* Not running: the end of the file */

	CHECK(!check_timer_read(fd, ""));

	/* A read waits until it expires */

	long long start = now_ms();
	CHECK(write(fd, "once 100\n", 9) == 9);
	CHECK(!check_timer_read(fd, "1\n"));
	CHECK(now_ms() - start >= 99);
	CHECK(!check_timer_read(fd, ""));

	/* poll() */

	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	start = now_ms();
	CHECK(write(fd, "once 1000", 9) == 9);
	CHECK(poll(&pfd, 1, 0) == 0);
	CHECK(poll(&pfd, 1, 50) == 0);
	CHECK(now_ms() - start >= 49);
	CHECK(poll(&pfd, 1, 5000) == 1 && pfd.revents == POLLIN);
	CHECK(now_ms() - start >= 999);
	CHECK(!check_timer_read(fd, "1\n"));

	/* Without waiting. The computer can stop the container at any moment for longer than a short time. */

	CHECK(!fcntl(fd, F_SETFL, O_NONBLOCK));
	CHECK(write(fd, "every 60000", 11) == 11);
	char buffer[16] = "";
	CHECK(FAILS(read(fd, buffer, sizeof(buffer)), EAGAIN));

	/* It counts the times that nobody was reading */

	CHECK(write(fd, "every 20", 8) == 8);
	usleep(90000);
	CHECK(read(fd, buffer, sizeof(buffer) - 1) > 0);
	CHECK(atoi(buffer) >= 4);
	CHECK(write(fd, "stop", 4) == 4);
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);

	CHECK(FAILS(write(fd, "every", 5), EINVAL));
	CHECK(FAILS(write(fd, "every 0", 7), EINVAL));
	CHECK(FAILS(write(fd, "every -1", 8), EINVAL));
	CHECK(FAILS(write(fd, "every 1x", 8), EINVAL));
	CHECK(FAILS(write(fd, "every 1sx", 9), EINVAL));
	CHECK(FAILS(write(fd, "once 1 after 1", 14), EINVAL));
	CHECK(FAILS(write(fd, "every 1 after", 13), EINVAL));
	CHECK(FAILS(write(fd, "every 1 after 0", 15), EINVAL));
	CHECK(FAILS(write(fd, "every 1 after 1 ", 16), EINVAL));
	CHECK(FAILS(write(fd, "every 99999999999999999999", 26), EINVAL));
	CHECK(!close(fd));

	/* Started by its options, and read with the C library. The time begins when the file is opened. */

	start = now_ms();
	FILE *file = fopen("/dev/every", "r");
	CHECK(file);

	for (int i = 0; i < 3; i++) {
		char line[16];

		CHECK(fgets(line, sizeof(line), file));
		CHECK(atoi(line) >= 1);
	}
	CHECK(now_ms() - start >= 80);
	CHECK(!fclose(file));

	/* The first time is not the same as the others */

	start = now_ms();
	fd = open("/dev/after", O_RDWR);
	pfd.fd = fd;
	CHECK(fd >= 0);
	CHECK(!check_timer_read(fd, "1\n"));
	CHECK(now_ms() - start >= 19 && now_ms() - start < 10000);
	CHECK(poll(&pfd, 1, 50) == 0);

	start = now_ms();
	CHECK(write(fd, "every 80ms after 10ms", 21) == 21);
	CHECK(!check_timer_read(fd, "1\n"));
	CHECK(poll(&pfd, 1, 5000) == 1);
	CHECK(now_ms() - start >= 89);

	/* Shorter than a millisecond */

	CHECK(write(fd, "every 500us", 11) == 11);
	usleep(100000);
	memset(buffer, 0, sizeof(buffer));
	CHECK(read(fd, buffer, sizeof(buffer) - 1) > 0);
	CHECK(atoi(buffer) >= 199);
	CHECK(!close(fd));

	return 0;
}

/* What timerfd_settime() of the Ocre SDK writes. Check docs/using/vfs/drivers/timerfd.md */

static int set_timerfd(int fd, bool absolute, int64_t first, int64_t period)
{
	struct timespec real, monotonic;

	clock_gettime(CLOCK_REALTIME, &real);
	clock_gettime(CLOCK_MONOTONIC, &monotonic);

	const int64_t data[] = {absolute, first, period, real.tv_sec * 1000000000LL + real.tv_nsec,
				monotonic.tv_sec * 1000000000LL + monotonic.tv_nsec};

	return write(fd, data, sizeof(data)) == sizeof(data) ? 0 : -1;
}

/* /dev/timerfd=timerfd */

static int test_timerfd(void)
{
	static const clockid_t clocks[] = {CLOCK_REALTIME, CLOCK_MONOTONIC};
	uint64_t count = 0;
	struct stat st;

	int fd = open("/dev/timerfd", O_RDWR | O_NONBLOCK);
	CHECK(fd >= 0);

	/* Not running: there is nothing to read */

	struct pollfd pfd = {.fd = fd, .events = POLLIN | POLLOUT};

	CHECK(FAILS(read(fd, &count, sizeof(count)), EAGAIN));
	CHECK(poll(&pfd, 1, 50) == 0);
	CHECK(!fcntl(fd, F_SETFL, 0));

	long long start = now_ms();
	CHECK(!set_timerfd(fd, false, 100000000, 0));
	CHECK(read(fd, &count, sizeof(count)) == 8 && count == 1);
	CHECK(now_ms() - start >= 99);

	/* The state. On Zephyr, the clock can still show the same time. */

	CHECK(!set_timerfd(fd, false, 3600000000000, 5500000000));
	CHECK(!fstat(fd, &st) && S_ISCHR(st.st_mode) && st.st_size == 5500000000);
	CHECK(st.st_mtim.tv_sec > 3500 && st.st_mtim.tv_sec <= 3600);

	/* It counts the times that nobody was reading */

	CHECK(!set_timerfd(fd, false, 10000000, 20000000));
	usleep(100000);
	CHECK(poll(&pfd, 1, 5000) == 1 && pfd.revents == POLLIN);
	CHECK(read(fd, &count, sizeof(count)) == 8 && count >= 5);

	/* With both clocks, also for a time in the past */

	for (uint32_t i = 0; i < 2; i++) {
		struct timespec now;

		start = now_ms();
		CHECK(write(fd, &i, sizeof(i)) == sizeof(i));
		CHECK(!clock_gettime(clocks[i], &now));

		const int64_t time = now.tv_sec * 1000000000LL + now.tv_nsec;

		CHECK(!set_timerfd(fd, true, time + 200000000, 0));
		CHECK(read(fd, &count, sizeof(count)) == 8 && count == 1);
		CHECK(now_ms() - start >= 180 && now_ms() - start < 5000);
		CHECK(!set_timerfd(fd, true, time, 60000000));
		CHECK(read(fd, &count, sizeof(count)) == 8 && count >= 4);
	}

	CHECK(!set_timerfd(fd, false, 0, 0));
	CHECK(poll(&pfd, 1, 50) == 0);
	CHECK(FAILS(read(fd, &count, 7), EINVAL));
	CHECK(FAILS(write(fd, "once 100", 8), EINVAL));
	CHECK(FAILS(set_timerfd(fd, false, -1, 0), EINVAL));
	CHECK(!close(fd));

	return 0;
}

/* What the documentation says about every file that is not a regular one (docs/using/vfs/Mounting.md) */

/* Both files of the driver random. The program must not notice which system it is. */

static int check_random(const char *path)
{
	/* What each read returns, although there is room for more */

	static const struct {
		size_t size, expected;
	} reads[] = {{1, 1}, {16, 16}, {255, 255}, {256, 256}, {257, 256}, {4096, 256}};
	char numbers[2][32] = {{0}};
	struct pollfd pfd = {.events = POLLIN | POLLOUT};
	struct stat st;

	int fd = open(path, O_RDWR);
	CHECK(fd >= 0);
	CHECK(!fstat(fd, &st) && S_ISCHR(st.st_mode) && !st.st_size);

	for (size_t i = 0; i < sizeof(reads) / sizeof(reads[0]); i++) {
		CHECK(read(fd, large[0], reads[i].size) == (ssize_t)reads[i].expected);
	}

	/* All the buffers together count as one */

	const struct iovec parts[] = {{large[0], 200}, {large[1], 200}};

	CHECK(readv(fd, parts, 2) == 256);

	/* It is ready since the first read, so nothing waits anymore */

	pfd.fd = fd;
	CHECK(poll(&pfd, 1, -1) == 1 && pfd.revents == (POLLIN | POLLOUT));
	CHECK(!fcntl(fd, F_SETFL, O_NONBLOCK));

	/* If they are the same, the file always returns the same ones. The probability that this happens to random
	 * numbers is 1 / 2^256.
	 */

	for (int i = 0; i < 2; i++) {
		CHECK(read(fd, numbers[i], sizeof(numbers[i])) == sizeof(numbers[i]));
	}

	CHECK(memcmp(numbers[0], numbers[1], sizeof(numbers[0])));

	/* This is discarded, also if it is much */

	CHECK(write(fd, "hello", 5) == 5);
	CHECK(write(fd, large[0], 4096) == 4096);
	CHECK(!close(fd));

	fd = open(path, O_WRONLY);
	CHECK(fd >= 0);
	CHECK(FAILS(read(fd, numbers[0], 1), EBADF));
	CHECK(!close(fd));

	/* The C library reads again until it has everything */

	FILE *file = fopen(path, "r");
	CHECK(file);
	CHECK(fread(large[0], 1, 5000, file) == 5000);
	CHECK(!fclose(file));

	return 0;
}

static int test_random(void)
{
	return check_random("/dev/random") || check_random("/dev/urandom");
}

static int check_every_device(const char *path, mode_t type)
{
	const struct timespec times[2] = {{.tv_sec = 1}, {.tv_sec = 1}};
	char buffer[4];
	char below[64];
	struct stat st;

	snprintf(below, sizeof(below), "%s/x", path);
	CHECK(!stat(path, &st) && (st.st_mode & S_IFMT) == type && !st.st_size);
	CHECK(!st.st_mtim.tv_sec && !st.st_atim.tv_sec && !st.st_ctim.tv_sec);
	CHECK(FAILS(open(below, O_RDONLY), ENOTDIR));
	CHECK(FAILS(open(path, O_RDONLY | O_DIRECTORY), ENOTDIR));
	CHECK(FAILS(open(path, O_RDWR | O_CREAT | O_EXCL, 0666), EEXIST));

	CHECK(FAILS(unlink(path), EBUSY));
	CHECK(FAILS(rename(path, "/other"), EBUSY));
	CHECK(FAILS(mkdir(path, 0777), EEXIST));
	CHECK(FAILS(symlink("x", path), EEXIST));
	CHECK(FAILS(link(path, "/other"), EXDEV));
	CHECK(FAILS(readlink(path, buffer, sizeof(buffer)), EINVAL));
	CHECK(FAILS(utimensat(AT_FDCWD, path, times, 0), EPERM));

	/* These two flags do nothing */

	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
	CHECK(fd >= 0);
	CHECK(!fstat(fd, &st) && (st.st_mode & S_IFMT) == type && !st.st_size);
	CHECK(!isatty(fd));
	CHECK(read(fd, buffer, 0) == 0);
	CHECK(write(fd, buffer, 0) == 0);
	CHECK(FAILS(lseek(fd, 0, SEEK_CUR), ESPIPE));
	CHECK(FAILS(lseek(fd, 0, SEEK_END), ESPIPE));
	CHECK(FAILS(pread(fd, buffer, 1, 0), ESPIPE));
	CHECK(FAILS(pwrite(fd, buffer, 1, 0), ESPIPE));
	CHECK(FAILS(ftruncate(fd, 0), EINVAL));
	CHECK(FAILS(futimens(fd, times), EPERM));
	CHECK(posix_fallocate(fd, 0, 1) == ENOTSUP);
	CHECK(!fsync(fd) && !fdatasync(fd));

	CHECK(!(fcntl(fd, F_GETFL) & (O_NONBLOCK | O_APPEND)));
	CHECK(!fcntl(fd, F_SETFL, O_NONBLOCK | O_APPEND));
	CHECK((fcntl(fd, F_GETFL) & (O_NONBLOCK | O_APPEND)) == (O_NONBLOCK | O_APPEND));
	CHECK(!fcntl(fd, F_SETFL, 0));
	CHECK(!close(fd));

	return 0;
}

/* /dev/null=null, /dev/tick=timer, /net/echo: tcp_client. The container does not have other files. */

static int test_every_device(void)
{
	char buffer[4] = "";
	struct pollfd pfd = {.events = POLLIN | POLLOUT};

	CHECK(!check_every_device("/dev/null", S_IFCHR));
	CHECK(!check_every_device("/dev/tick", S_IFCHR));
	CHECK(!check_every_device("/dev/random", S_IFCHR));
	CHECK(!check_every_device("/net/echo", S_IFSOCK));

	/* The directories that lead to them */

	CHECK(FAILS(open("/dev/new", O_WRONLY | O_CREAT, 0666), EROFS));
	CHECK(FAILS(mkdir("/dev/new", 0777), EROFS));
	CHECK(FAILS(unlink("/dev/new"), EROFS));
	CHECK(FAILS(open("/dev", O_RDONLY | O_CREAT, 0666), EISDIR));
	CHECK(FAILS(symlink("x", "/dev"), EEXIST));

	/* The functions for sockets */

	int fd = open("/dev/null", O_RDWR | O_NONBLOCK);
	CHECK(fd >= 0);
	CHECK(FAILS(send(fd, "x", 1, 0), ENOTSOCK));
	CHECK(FAILS(recv(fd, buffer, 1, 0), ENOTSOCK));
	CHECK(FAILS(shutdown(fd, SHUT_RDWR), ENOTSOCK));
	CHECK(FAILS(accept(fd, NULL, NULL), ENOTSOCK));
	pfd.fd = fd;
	CHECK(poll(&pfd, 1, -1) == 1 && pfd.revents == (POLLIN | POLLOUT));

	fd = open("/net/echo", O_RDWR);
	CHECK(fd >= 0);
	CHECK(FAILS(recv(fd, buffer, 1, MSG_PEEK), ENOTSUP));
	CHECK(FAILS(accept(fd, NULL, NULL), ENOTSOCK));

	/* A timer that is not running, and one that is */

	fd = open("/dev/tick", O_RDWR);
	CHECK(fd >= 0);
	pfd.fd = fd;
	CHECK(poll(&pfd, 1, -1) == 1 && pfd.revents == (POLLIN | POLLOUT));
	CHECK(write(fd, "once 100", 8) == 8);
	CHECK(poll(&pfd, 1, -1) == 1 && pfd.revents == POLLOUT);
	usleep(110000);
	CHECK(FAILS(read(fd, buffer, 1), EMSGSIZE));
	CHECK(read(fd, buffer, 2) == 2);

	return 0;
}

/* /file: bind. Several buffers are one write or read. */

static int test_vectors(void)
{
	char one[3] = "", two[8] = "";
	struct iovec out[] = {{"ab", 2}, {"", 0}, {"cdefg", 5}};
	struct iovec in[] = {{one, 2}, {two, sizeof(two) - 1}};
	struct iovec too_large[] = {{large[0], 30000}, {large[0] + 30000, 30000}, {large[1], 30000}};

	int fd = open("/file", O_RDWR | O_TRUNC);
	CHECK(fd >= 0);
	CHECK(writev(fd, out, 3) == 7);
	CHECK(lseek(fd, 0, SEEK_CUR) == 7);
	CHECK(lseek(fd, 0, SEEK_SET) == 0);
	CHECK(readv(fd, in, 2) == 7);
	CHECK(!strcmp(one, "ab") && !strcmp(two, "cdefg"));

	/* At most 64 KB, and the line of a datagram. The rest needs another call. */

	memset(large, 'x', sizeof(large));
	CHECK(writev(fd, too_large, 3) == 65536 + 64);
	memset(large, 'y', sizeof(large));
	CHECK(lseek(fd, 0, SEEK_SET) == 0);
	CHECK(readv(fd, too_large, 3) == 65536 + 64);
	CHECK(!memcmp(large[0], "abcdefgx", 8) && large[1][5599] == 'x');
	CHECK(!ftruncate(fd, 0));

	return 0;
}

/* /dev/tick=timer. stdin is a socket: the test writes "x" after it gets "ready". */

static int test_poll_mixed(void)
{
	char buffer[16];
	int fd = open("/dev/tick", O_RDWR);
	CHECK(fd >= 0);

	struct pollfd pfds[] = {{.fd = 0, .events = POLLIN}, {.fd = fd, .events = POLLIN}};

	/* Neither */

	long long start = now_ms();
	CHECK(write(fd, "once 300", 8) == 8);
	CHECK(poll(pfds, 2, 50) == 0);
	CHECK(now_ms() - start >= 49);

	/* The virtual one */

	CHECK(poll(pfds, 2, 5000) == 1);
	CHECK(!pfds[0].revents && pfds[1].revents == POLLIN);
	CHECK(now_ms() - start >= 299 && now_ms() - start < 3000);
	CHECK(!check_timer_read(fd, "1\n"));

	/* The one of the host */

	CHECK(write(fd, "once 60000", 10) == 10);
	CHECK(write(1, "ready", 5) == 5);
	start = now_ms();
	CHECK(poll(pfds, 2, 20000) == 1);
	CHECK(pfds[0].revents == POLLIN && !pfds[1].revents);
	CHECK(now_ms() - start < 10000);

	/* Both */

	CHECK(write(fd, "stop", 4) == 4);
	CHECK(poll(pfds, 2, 5000) == 2);
	CHECK(read(0, buffer, sizeof(buffer)) == 1);

	/* Closed */

	CHECK(!close(fd));
	CHECK(poll(pfds, 2, 5000) == 1);
	CHECK(pfds[1].revents == POLLNVAL);

	return 0;
}

/* /dev/tick=timer. The C library only asks for relative times, so this does not use it. */

static int test_poll_absolute(void)
{
	int fd = open("/dev/tick", O_RDWR);
	CHECK(fd >= 0);
	CHECK(write(fd, "once 3600000", 12) == 12);

	static const __wasi_clockid_t clocks[] = {__WASI_CLOCKID_MONOTONIC, __WASI_CLOCKID_REALTIME};

	for (int i = 0; i < 2; i++) {
		const long long start = now_ms();
		__wasi_event_t events[2];
		__wasi_timestamp_t now;
		__wasi_size_t count;
		__wasi_subscription_t subscriptions[] = {
			{.userdata = 1, .u = {.tag = __WASI_EVENTTYPE_FD_READ, .u.fd_read.file_descriptor = fd}},
			{.userdata = 2,
			 .u = {.tag = __WASI_EVENTTYPE_CLOCK,
			       .u.clock = {.id = clocks[i], .flags = __WASI_SUBCLOCKFLAGS_SUBSCRIPTION_CLOCK_ABSTIME}}},
		};

		/* In the future */

		CHECK(!__wasi_clock_time_get(clocks[i], 1, &now));
		subscriptions[1].u.u.clock.timeout = now + 200000000;
		CHECK(!__wasi_poll_oneoff(subscriptions, events, 2, &count));
		CHECK(count == 1 && events[0].userdata == 2 && !events[0].error);
		CHECK(now_ms() - start >= 199 && now_ms() - start < 5000);

		/* In the past */

		subscriptions[1].u.u.clock.timeout = now;
		CHECK(!__wasi_poll_oneoff(subscriptions, events, 2, &count));
		CHECK(count == 1 && events[0].userdata == 2 && !events[0].error);
		CHECK(now_ms() - start < 5000);
	}

	return 0;
}

static volatile sig_atomic_t stopped;

static void handle_stop(int number)
{
	(void)number;
	stopped = 1;
}

/* Waits forever in one function. The test kills the container, or stops it. Then the handler runs, and the function
 * fails with EINTR.
 *
 * /dev/tick=timer, /test=test, where "never" is never ready. The others only exist if the test uses them. */

static int test_wait(const char *operation, bool stop)
{
	static const struct {
		const char *operation, *path;
		int flags;
	} files[] = {
		/* clang-format off */
		{"read", "/test/never", O_RDWR},
		{"write", "/test/never", O_RDWR},
		{"accept", "/test/never", O_RDWR},
		{"poll", "/test/never", O_RDWR},
		{"poll-mixed", "/test/never", O_RDWR},
		{"read-timer", "/dev/tick", O_RDWR},
		{"poll-timer", "/dev/tick", O_RDWR},
		{"poll-mixed-timer", "/dev/tick", O_RDWR},
		{"receive", "/net/echo", O_RDWR},
		{"send", "/net/full", O_RDWR},
		{"read-datagram", "/net/udp-listen/127.0.0.1:0", O_RDWR},
		{"poll-datagram", "/net/udp-listen/127.0.0.1:0", O_RDWR},
		{"read-button", "/dev/button/edge", O_RDONLY},
		{"read-idle", "/dev/timerfd", O_RDWR},
		{"poll-idle", "/dev/timerfd", O_RDWR},
		{"poll-mixed-idle", "/dev/timerfd", O_RDWR},
		{"read-messages", "/bus/a", O_RDONLY},
		{"poll-messages", "/bus/a", O_RDONLY},
		{"poll-mixed-messages", "/bus/a", O_RDONLY},
		{"accept-stream", "/server", O_RDWR},
		{"poll-stream", "/server", O_RDWR},
		{"open-stream", "/server", O_RDWR},
		{"read-stream", "/server", O_RDWR},
		{"write-stream", "/server", O_RDWR},
		{"poll-mixed-stream", "/server", O_RDWR},
		{"read-pipe", "/pipe", O_RDWR},
		{"write-pipe", "/pipe", O_RDWR},
		{"poll-pipe", "/pipe", O_RDWR},
		{"poll-mixed-pipe", "/pipe", O_RDWR},
		/* clang-format on */
	};
	char buffer[128];
	ssize_t rc = -1;
	int fd = -1;

	if (stop) {
		CHECK(signal(SIGTERM, handle_stop) != SIG_ERR);
	}

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		if (!strcmp(files[i].operation, operation)) {
			fd = open(files[i].path, files[i].flags);
			CHECK(fd >= 0);
		}
	}

	if (strstr(operation, "timer")) {
		CHECK(write(fd, "once 3600000", 12) == 12);
	}

	if (!strcmp(operation, "open-stream")) {
		/* The queue of the server is full */

		do {
			rc = open("/client", O_RDWR | O_NONBLOCK);
			CHECK(rc >= 0);
		} while (write((int)rc, "x", 1) == 1);
	} else if (!strcmp(operation, "read-stream") || !strcmp(operation, "write-stream")) {
		fd = open("/client", O_RDWR);
		CHECK(fd >= 0);
	}

	struct pollfd pfds[] = {{.fd = fd, .events = POLLIN}, {.fd = 0, .events = POLLIN}};

	CHECK(write(1, "ready", 5) == 5);
	errno = 0;

	if (!strcmp(operation, "open")) {
		rc = open("/test/never-open", O_RDWR);
	} else if (!strcmp(operation, "open-connection")) {
		rc = open("/net/full", O_RDWR);
	} else if (!strcmp(operation, "open-stream")) {
		rc = open("/client", O_RDWR);
	} else if (!strncmp(operation, "accept", 6)) {
		rc = accept(fd, NULL, NULL);
	} else if (!strcmp(operation, "write")) {
		rc = write(fd, "x", 1);
	} else if (!strcmp(operation, "send") || !strcmp(operation, "write-stream") ||
		   !strcmp(operation, "write-pipe")) {
		/* Until the buffers of both sides are full */

		while ((rc = write(fd, large[0], sizeof(large[0]))) > 0) {
		}
	} else if (!strncmp(operation, "poll", 4)) {
		rc = poll(pfds, strstr(operation, "mixed") ? 2 : 1, -1);
	} else {
		rc = read(fd, buffer, sizeof(buffer));
	}

	CHECK(stop && rc < 0 && errno == EINTR && stopped);

	return 0;
}

/* The directory of the second argument is mounted from the host, with the files "hidden" and "visible", that contain
 * "host". There is a null driver on "hidden", and another one on "added". */

static int test_priority(const char *directory)
{
	char path[256];
	char buffer[16] = "";
	int type;

	snprintf(path, sizeof(path), "%s/visible", directory);
	int fd = open(path, O_RDONLY);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "host", 4));
	CHECK(!close(fd));

	snprintf(path, sizeof(path), "%s/hidden", directory);
	fd = open(path, O_RDWR | O_TRUNC);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(write(fd, "container", 9) == 9);
	CHECK(!close(fd));
	CHECK(FAILS(unlink(path), EBUSY));

	CHECK(count_entries(directory, "visible", &type) == 1 && type == DT_REG);
	CHECK(count_entries(directory, "hidden", &type) == 1 && type == DT_CHR);
	CHECK(count_entries(directory, "added", &type) == 1 && type == DT_CHR);
	CHECK(count_entries(directory, ".", &type) <= 1); /* Zephyr does not have it */

	/* Many entries, so that they do not fit in one call */

	for (int i = 0; i < 60; i++) {
		snprintf(path, sizeof(path), "%s/file-with-a-longer-name-%d", directory, i);
		fd = open(path, O_WRONLY | O_CREAT, 0666);
		CHECK(fd >= 0);
		CHECK(!close(fd));
	}

	for (int i = 0; i < 60; i += 19) {
		snprintf(path, sizeof(path), "file-with-a-longer-name-%d", i);
		CHECK(count_entries(directory, path, &type) == 1);
	}

	CHECK(count_entries(directory, "hidden", &type) == 1);

	for (int i = 0; i < 60; i++) {
		snprintf(path, sizeof(path), "%s/file-with-a-longer-name-%d", directory, i);
		CHECK(!unlink(path));
	}

	/* Through a directory that is open */

	int dir = open(directory, O_RDONLY | O_DIRECTORY);
	CHECK(dir >= 0);
	fd = openat(dir, "hidden", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(!close(fd));
	CHECK(!close(dir));

	return 0;
}

/* With the filesystem capability, the own files continue to work */

static int test_filesystem(void)
{
	char buffer[16] = "";
	int type;

	int fd = open("/own.txt", O_RDWR | O_CREAT | O_TRUNC, 0666);
	CHECK(fd >= 0);
	CHECK(write(fd, "own", 3) == 3);
	CHECK(lseek(fd, 0, SEEK_SET) == 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 3 && !strcmp(buffer, "own"));
	CHECK(!close(fd));

	CHECK(count_entries("/", "own.txt", &type) == 1 && type == DT_REG);
	CHECK(!unlink("/own.txt"));

	return test_list();
}

/* What was written to stdout before is seen by the test, and the rest not */

static int test_freopen(void)
{
	printf("before");
	fflush(stdout);
	CHECK(freopen("/dev/null", "w", stdout));
	CHECK(fileno(stdout) == 1);
	printf("after");
	CHECK(!fflush(stdout));
	CHECK(FAILS(lseek(1, 0, SEEK_CUR), ESPIPE));
	CHECK(!fclose(stdout));

	return 0;
}

static bool has_content(const char *path, const char *content)
{
	char buffer[32];
	int fd = open(path, O_RDONLY);
	ssize_t len = fd < 0 ? -1 : read(fd, buffer, sizeof(buffer));

	if (fd >= 0) {
		close(fd);
	}

	return len == (ssize_t)strlen(content) && !memcmp(buffer, content, len);
}

/* /dev/null=null, /test=test, /file: a file of the host with "host" */

static int test_limit(void)
{
	int fds[1024];
	int count = 0;
	int server = open("/test/server", O_RDWR);

	CHECK(server >= 0);

	while (count < 1024 && (fds[count] = open("/dev/null", O_RDONLY)) >= 0) {
		count++;
	}

	CHECK(errno == EMFILE);
	CHECK(count >= 8 && count < 1024);

	/* The drivers do not notice what fails: no client is lost, and the file keeps what it has */

	CHECK(FAILS(accept(server, NULL, NULL), EMFILE));
	CHECK(FAILS(open("/test/messages", O_RDONLY), EMFILE));
	CHECK(FAILS(open("/test", O_RDONLY | O_DIRECTORY), EMFILE));
	CHECK(FAILS(open("/file", O_WRONLY | O_TRUNC), EMFILE));
	CHECK(!close(fds[--count]));
	CHECK(has_content("/file", "host"));

	/* What fails for another reason does not use one of them */

	for (int i = 0; i < 3; i++) {
		CHECK(FAILS(open("/test/slow-error", O_RDONLY), ECONNREFUSED));
	}

	int client = accept(server, NULL, NULL);
	CHECK(client >= 0);
	CHECK(send(client, "ping", 4, 0) == 4);
	CHECK(FAILS(open("/dev/null", O_RDONLY), EMFILE));
	CHECK(!close(client));
	CHECK(!close(server));

	while (count) {
		CHECK(!close(fds[--count]));
	}

	int fd = open("/dev/null", O_RDONLY);
	CHECK(fd >= 0);

	return 0;
}

/* /test=test: the driver is in the test. See there what it does. */

static int test_driver(void)
{
	char buffer[64] = "";
	struct stat st;
	int type;

	/* It is a directory */

	CHECK(!stat("/test", &st) && S_ISDIR(st.st_mode));
	CHECK(!stat("/test/file", &st) && S_ISREG(st.st_mode) && st.st_size == 10);
	CHECK(FAILS(stat("/test/missing", &st), ENOENT));
	CHECK(count_entries("/test", "file", &type) == 1 && type == DT_REG);
	CHECK(count_entries("/test", "messages", &type) == 1 && type == DT_CHR);
	CHECK(count_entries("/test", ".", &type) == 1);
	CHECK(FAILS(open("/test", O_WRONLY), EISDIR));

	/* A file with a position */

	int fd = open("/test/file", O_RDWR);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, 4) == 4 && !memcmp(buffer, "0123", 4));
	CHECK(read(fd, buffer, 64) == 6 && !memcmp(buffer, "456789", 6));
	CHECK(read(fd, buffer, 64) == 0);
	CHECK(lseek(fd, -2, SEEK_END) == 8);
	CHECK(read(fd, buffer, 1) == 1 && buffer[0] == '8');
	CHECK(lseek(fd, 0, SEEK_CUR) == 9);
	CHECK(FAILS(lseek(fd, -100, SEEK_CUR), EINVAL));
	CHECK(pread(fd, buffer, 2, 3) == 2 && !memcmp(buffer, "34", 2));
	CHECK(pwrite(fd, "ab", 2, 0) == 2);
	CHECK(lseek(fd, 0, SEEK_CUR) == 9);
	CHECK(pread(fd, buffer, 3, 0) == 3 && !memcmp(buffer, "ab2", 3));
	CHECK(pwrite(fd, "01", 2, 0) == 2);
	CHECK(!close(fd));

	/* Each read is a message, also when the C library uses two buffers. A message that does not fit is not lost. */

	fd = open("/test/messages", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 3 && !memcmp(buffer, "one", 3));
	CHECK(FAILS(read(fd, buffer, 2), EMSGSIZE));
	CHECK(read(fd, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "three", 5));
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(!close(fd));

	/* Opening takes time, and another thread of the driver tells when it finishes */

	long long start = now_ms();
	fd = open("/test/slow", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(now_ms() - start >= 99 && now_ms() - start < 900);
	CHECK(read(fd, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "done", 4));
	CHECK(!close(fd));

	fd = open("/test/slow", O_RDONLY | O_NONBLOCK);
	CHECK(fd >= 0);
	CHECK(FAILS(read(fd, buffer, sizeof(buffer)), EAGAIN));
	struct pollfd pfd = {.fd = fd, .events = POLLIN};
	CHECK(poll(&pfd, 1, 5000) == 1 && pfd.revents == POLLIN);
	CHECK(read(fd, buffer, sizeof(buffer)) == 4);
	CHECK(!close(fd));

	CHECK(FAILS(open("/test/slow-error", O_RDONLY), ECONNREFUSED));

	/* A server */

	fd = open("/test/server", O_RDWR);
	CHECK(fd >= 0);
	int client = accept(fd, NULL, NULL);
	CHECK(client >= 0);
	CHECK(send(client, "ping", 4, 0) == 4);
	CHECK(recv(client, buffer, sizeof(buffer), 0) == 4 && !memcmp(buffer, "ping", 4));
	CHECK(!shutdown(client, SHUT_WR));
	CHECK(!close(client));
	CHECK(!close(fd));

	/* Files left open are closed by Ocre */

	CHECK(open("/test/messages", O_RDONLY) >= 0);

	return 0;
}

/* /test=test. The driver wakes up poll() also when it is waiting for a file of the host. If not, it takes one second.
 */

static int test_driver_poll_mixed(void)
{
	for (int i = 0; i < 3; i++) {
		int fd = open("/test/slow", O_RDONLY | O_NONBLOCK);
		CHECK(fd >= 0);
		struct pollfd pfds[] = {{.fd = 0, .events = POLLIN}, {.fd = fd, .events = POLLIN}};
		long long start = now_ms();
		CHECK(poll(pfds, 2, 5000) == 1 && pfds[1].revents == POLLIN);
		CHECK(now_ms() - start < 700);
		CHECK(!close(fd));
	}

	return 0;
}

/* The test has an echo server. It is slow to answer, so that reads have to wait.
 *
 * /net/echo, /net/refused: tcp_client to the server, and to a port where nobody listens */

static int test_tcp(void)
{
	char *sent = large[0], *received = large[1];
	const size_t size = sizeof(large[0]);
	char buffer[64] = "";
	struct stat st;

	CHECK(!stat("/net/echo", &st) && S_ISSOCK(st.st_mode));

	int fd = open("/net/echo", O_RDWR);
	CHECK(fd >= 0);
	CHECK(write(fd, "hello", 5) == 5);
	CHECK(read(fd, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "hello", 5));

	/* The same with the functions of sockets */

	CHECK(send(fd, "again", 5, 0) == 5);
	CHECK(recv(fd, buffer, sizeof(buffer), 0) == 5 && !memcmp(buffer, "again", 5));

	/* What arrives wakes up the container. If not, it takes one second. */

	for (int i = 0; i < 3; i++) {
		long long start = now_ms();

		CHECK(write(fd, "x", 1) == 1);
		CHECK(read(fd, buffer, sizeof(buffer)) == 1);
		CHECK(now_ms() - start < 700);
	}

	/* The server closes the connection after this */

	CHECK(write(fd, "bye", 3) == 3);
	CHECK(read(fd, buffer, sizeof(buffer)) == 3 && !memcmp(buffer, "bye", 3));
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(!close(fd));

	/* With the C library */

	FILE *file = fopen("/net/echo", "r+");
	CHECK(file);
	CHECK(fprintf(file, "line %d\n", 1) == 7);
	CHECK(!fflush(file));
	CHECK(fgets(buffer, sizeof(buffer), file) && !strcmp(buffer, "line 1\n"));
	CHECK(!fclose(file));

	/* More than what fits in the buffers of the system, without waiting in read() or write() */

	fd = open("/net/echo", O_RDWR | O_NONBLOCK);
	CHECK(fd >= 0);

	size_t written = 0, read_size = 0;

	for (size_t i = 0; i < size; i++) {
		sent[i] = (char)(i * 7 + i / 256);
	}

	while (read_size < size) {
		struct pollfd pfd = {.fd = fd, .events = POLLIN | (written < size ? POLLOUT : 0)};

		CHECK(poll(&pfd, 1, 10000) == 1);

		if (pfd.revents & POLLOUT) {
			ssize_t n = write(fd, sent + written, size - written);

			CHECK(n > 0 || errno == EAGAIN);
			written += n > 0 ? n : 0;
		}

		if (pfd.revents & POLLIN) {
			ssize_t n = read(fd, received + read_size, size - read_size);

			CHECK(n > 0 || errno == EAGAIN);
			read_size += n > 0 ? n : 0;
		}
	}

	CHECK(!memcmp(sent, received, size));
	CHECK(FAILS(read(fd, buffer, 1), EAGAIN));

	/* Two connections: only the second one has something */

	int other = open("/net/echo", O_RDWR);
	CHECK(other >= 0);
	struct pollfd pfds[] = {{.fd = fd, .events = POLLIN}, {.fd = other, .events = POLLIN}};
	CHECK(poll(pfds, 2, 50) == 0);
	CHECK(write(other, "x", 1) == 1);
	CHECK(poll(pfds, 2, 10000) == 1 && pfds[1].revents == POLLIN);
	CHECK(!close(other));
	CHECK(!close(fd));

	/* Errors */

	CHECK(FAILS(open("/net/refused", O_RDWR), ECONNREFUSED));

	fd = open("/net/refused", O_RDWR | O_NONBLOCK);
	if (fd >= 0) {
		struct pollfd pfd = {.fd = fd, .events = POLLOUT};

		CHECK(poll(&pfd, 1, 10000) == 1);
		CHECK(FAILS(write(fd, "x", 1), ECONNREFUSED));
		CHECK(!close(fd));
	} else {
		CHECK(errno == ECONNREFUSED);
	}

	return 0;
}

/* Two clients of the same server, in the same container. The server can be opened again at once. */

static int check_server(const char *server_path, const char *client_path)
{
	char buffer[16];
	struct stat st;

	CHECK(!stat(server_path, &st) && S_ISSOCK(st.st_mode));
	CHECK(!stat(client_path, &st) && S_ISSOCK(st.st_mode));

	for (int round = 0; round < 2; round++) {
		CHECK(FAILS(open(client_path, O_RDWR), ECONNREFUSED));

		int server = open(server_path, O_RDWR | O_NONBLOCK);
		CHECK(server >= 0);
		CHECK(FAILS(open(server_path, O_RDWR), EADDRINUSE));
		CHECK(FAILS(accept(server, NULL, NULL), EAGAIN));
		CHECK(FAILS(read(server, buffer, 1), ENOTCONN));
		CHECK(FAILS(write(server, "x", 1), ENOTCONN));
		CHECK(FAILS(shutdown(server, SHUT_RDWR), ENOTCONN));

		int clients[2], accepted[2];

		for (int i = 0; i < 2; i++) {
			struct pollfd pfd = {.fd = server, .events = POLLIN};

			CHECK(poll(&pfd, 1, 0) == 0);
			clients[i] = open(client_path, O_RDWR);
			CHECK(clients[i] >= 0);
			CHECK(poll(&pfd, 1, 5000) == 1 && pfd.revents == POLLIN);
			accepted[i] = accept(server, NULL, NULL);
			CHECK(accepted[i] >= 0);
			CHECK(!fstat(accepted[i], &st) && S_ISSOCK(st.st_mode));
			CHECK(FAILS(accept(accepted[i], NULL, NULL), EINVAL));
		}

		/* A client only gets what is for it */

		CHECK(write(clients[0], "one", 3) == 3);
		CHECK(write(clients[1], "second", 6) == 6);
		CHECK(read(accepted[1], buffer, sizeof(buffer)) == 6 && !memcmp(buffer, "second", 6));
		CHECK(read(accepted[0], buffer, sizeof(buffer)) == 3 && !memcmp(buffer, "one", 3));
		CHECK(send(accepted[1], "b", 1, 0) == 1);
		CHECK(recv(clients[1], buffer, sizeof(buffer), 0) == 1 && buffer[0] == 'b');

		/* The connections continue without the server */

		CHECK(!close(server));
		CHECK(write(accepted[0], "a", 1) == 1);
		CHECK(read(clients[0], buffer, sizeof(buffer)) == 1 && buffer[0] == 'a');

		/* The server ends them, so the system could keep the port */

		for (int i = 0; i < 2; i++) {
			CHECK(!close(accepted[i]));
			CHECK(read(clients[i], buffer, sizeof(buffer)) == 0);
			CHECK(!close(clients[i]));
		}
	}

	return 0;
}

/* The number of an open socket in the directory /net/sockets, or 0 */

static unsigned long long get_number(int fd)
{
	struct stat st;

	return !fstat(fd, &st) && S_ISSOCK(st.st_mode) ? st.st_ino : 0;
}

/* Gets the line of this file that begins with name and a space. Returns if it is there. */

static bool get_line(int fd, const char *name, char *value, size_t size)
{
	char path[48], line[128];
	bool found = false;

	snprintf(path, sizeof(path), "/net/sockets/%llu", get_number(fd));

	FILE *file = fopen(path, "r");

	while (file && !found && fgets(line, sizeof(line), file)) {
		if (!strncmp(line, name, strlen(name)) && line[strlen(name)] == ' ') {
			line[strcspn(line, "\n")] = '\0';
			snprintf(value, size, "%s", line + strlen(name) + 1);
			found = true;
		}
	}

	if (file) {
		fclose(file);
	}

	return found;
}

/* The capability "networking", and with this port of the device itself: /server=tcp_server and /client=tcp_client */

static int test_network(const char *port)
{
	static const char *const directories[] = {"tcp", "tcp-listen", "udp", "udp-listen", "dns", "sockets"};
	char server[40], client[48], buffer[64];
	int type;

	CHECK(count_entries("/", "net", &type) == 1 && type == DT_DIR);

	for (int i = 0; i < 6; i++) {
		CHECK(count_entries("/net", directories[i], &type) == 1 && type == DT_DIR);
	}

	CHECK(count_entries("/net/tcp", "x", &type) == 0);
	CHECK(FAILS(open("/net/tcp", O_RDWR), EISDIR));
	CHECK(FAILS(open("/net/listen", O_RDWR), ENOENT));
	CHECK(FAILS(open("/net/tcp/127.0.0.1", O_RDWR), ENOENT));
	CHECK(FAILS(open("/net/tcp-listen/x", O_RDWR | O_CREAT, 0666), ENOENT));
	CHECK(FAILS(unlink("/net/tcp"), EBUSY) || errno == EROFS);

	CHECK(!check_server("/server", "/client"));
	snprintf(server, sizeof(server), "/net/tcp-listen/%s", port);
	snprintf(client, sizeof(client), "/net/tcp/127.0.0.1:%s", port);
	CHECK(!check_server(server, client));
	CHECK(!check_server("/server", client));

	/* A free port, and who is connected */

	int fds[3] = {open("/net/tcp-listen/127.0.0.1:0", O_RDWR)};

	CHECK(fds[0] >= 0);
	CHECK(get_line(fds[0], "state", buffer, sizeof(buffer)) && !strcmp(buffer, "listening"));
	CHECK(get_line(fds[0], "local", buffer, sizeof(buffer)) && !strncmp(buffer, "127.0.0.1:", 10));
	snprintf(client, sizeof(client), "/net/tcp/%s", buffer);
	fds[1] = open(client, O_RDWR);
	CHECK(fds[1] >= 0);
	fds[2] = accept(fds[0], NULL, NULL);
	CHECK(fds[2] >= 0);
	CHECK(get_number(fds[2]) == get_number(fds[1]) + 1);
	CHECK(get_line(fds[1], "local", buffer, sizeof(buffer)));
	CHECK(get_line(fds[2], "remote", client, sizeof(client)) && !strcmp(client, buffer));

	for (int i = 0; i < 3; i++) {
		snprintf(buffer, sizeof(buffer), "%llu", get_number(fds[i]));
		CHECK(count_entries("/net/sockets", buffer, &type) == 1 && type == DT_CHR);
		CHECK(!close(fds[i]));
		CHECK(count_entries("/net/sockets", buffer, &type) == 0);
	}

	/* An address needs no question */

	int fd = open("/net/dns/127.0.0.1", O_RDONLY);

	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 10 && !memcmp(buffer, "127.0.0.1\n", 10));
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(!close(fd));
	CHECK(FAILS(open("/net/dns/127.0.0.1", O_RDWR), EACCES));

	/* Files left open are closed by Ocre */

	CHECK(open("/server", O_RDWR) >= 0);
	CHECK(open("/client", O_RDWR) >= 0);

	return 0;
}

/* /net=net,udp. On some systems, the sender gets to know that nobody listens. */

static int test_udp(bool is_told)
{
	char own[64], path[96], from[64], expected[96], buffer[128];
	int type;

	CHECK(count_entries("/net", "udp", &type) == 1 && count_entries("/net", "tcp", &type) == 0);
	CHECK(FAILS(open("/net/tcp/127.0.0.1:1", O_RDWR), EACCES));

	int server = open("/net/udp-listen/127.0.0.1:0", O_RDWR | O_NONBLOCK);

	CHECK(server >= 0);
	CHECK(FAILS(read(server, buffer, sizeof(buffer)), EAGAIN));
	CHECK(FAILS(accept(server, NULL, NULL), EINVAL));
	CHECK(FAILS(shutdown(server, SHUT_RDWR), ENOTCONN));
	CHECK(FAILS(write(server, "hello", 5), EINVAL));
	CHECK(get_line(server, "state", buffer, sizeof(buffer)) && !strcmp(buffer, "open"));
	CHECK(get_line(server, "local", own, sizeof(own)));
	snprintf(path, sizeof(path), "/net/udp/%s", own);

	int client = open(path, O_RDWR);
	struct pollfd pfds[] = {{.fd = server, .events = POLLIN}, {.fd = client, .events = POLLIN | POLLOUT}};
	struct iovec parts[] = {{"he", 2}, {"", 0}, {"llo", 3}};
	struct iovec too_large[] = {{large[0], sizeof(large[0])}, {large[1], 65}};

	CHECK(client >= 0);
	CHECK(get_line(client, "local", from, sizeof(from)));

	if (!strncmp(from, "0.0.0.0:", 8)) {
		/* Zephyr does not tell which address it uses, only the port */

		snprintf(expected, sizeof(expected), "127.0.0.1:%s", from + 8);
		strcpy(from, expected);
	}

	CHECK(poll(pfds, 2, 0) == 1 && pfds[1].revents == POLLOUT);

	/* Several parts are one datagram, and the next one is not in the same read */

	CHECK(writev(client, parts, 3) == 5);
	CHECK(send(client, "next", 4, 0) == 4);
	CHECK(poll(pfds, 1, 5000) == 1 && pfds[0].revents == POLLIN);
	CHECK(FAILS(read(server, buffer, 64), EINVAL));
	snprintf(expected, sizeof(expected), "%s\nhello", from);

	const ssize_t size = read(server, buffer, sizeof(buffer));

	CHECK(size == (ssize_t)strlen(expected) && !memcmp(buffer, expected, size));

	/* It can be sent back without a change */

	CHECK(write(server, buffer, size) == size);
	CHECK(read(client, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "hello", 5));

	/* The line and the data can be in two parts, in both directions */

	char line[64], data[8];
	struct iovec in[] = {{line, sizeof(line)}, {data, sizeof(data)}};

	CHECK(poll(pfds, 1, 5000) == 1);
	CHECK(readv(server, in, 2) == (ssize_t)strlen(from) + 5);
	CHECK(!memcmp(line, from, strlen(from)) && line[strlen(from)] == '\n');

	/* It is never cut into two datagrams */

	CHECK(FAILS(writev(client, too_large, 2), EMSGSIZE));
	CHECK(FAILS(write(client, large[0], 65508), EMSGSIZE) || errno == ENOMEM); /* ENOMEM on Zephyr */

	/* Nobody is there anymore */

	CHECK(!close(server));
	CHECK(write(client, "x", 1) == 1);
	CHECK(!is_told || FAILS(read(client, buffer, sizeof(buffer)), ECONNREFUSED));
	CHECK(FAILS(open("/net/udp/224.0.0.1:9", O_RDWR), EACCES));

	/* Without an address, it can be for IPv4 and IPv6. A client with IPv4 still has its usual address. */

	server = open("/net/udp-listen/0", O_RDWR);
	CHECK(server >= 0);
	CHECK(get_line(server, "local", own, sizeof(own)));
	snprintf(path, sizeof(path), "/net/udp/127.0.0.1%s", strrchr(own, ':'));
	client = open(path, O_RDWR);
	CHECK(client >= 0);
	CHECK(write(client, "hello", 5) == 5);

	const ssize_t received = read(server, buffer, sizeof(buffer));

	CHECK(received > 16 && !memcmp(buffer, "127.0.0.1:", 10) && !memcmp(buffer + received - 6, "\nhello", 6));
	CHECK(write(server, buffer, received) == received);
	CHECK(read(client, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "hello", 5));

	/* The same multicast address as above, for IPv6. A system without IPv6 does not know this form. */

	CHECK(FAILS(write(server, "[::ffff:e000:1]:9\nhello", 23), EACCES) || errno == EINVAL);

	return 0;
}

/* /net/echo: the end of one side is not the end of the other one */

static int test_tcp_half_close(void)
{
	char buffer[8];
	int fd = open("/net/echo", O_RDWR);

	CHECK(fd >= 0);
	CHECK(send(fd, "hello", 5, 0) == 5);
	CHECK(!shutdown(fd, SHUT_WR));
	CHECK(recv(fd, buffer, sizeof(buffer), 0) == 5 && !memcmp(buffer, "hello", 5));
	CHECK(recv(fd, buffer, sizeof(buffer), 0) == 0);
	CHECK(FAILS(write(fd, "x", 1), EPIPE));
	CHECK(!close(fd));

	return 0;
}

/* /net/name: like /net/echo, but with a name. /net/unknown: with a name that does not exist. */

static int test_tcp_name(void)
{
	char buffer[8];

	int fd = open("/net/name", O_RDWR);
	CHECK(fd >= 0);
	CHECK(write(fd, "hello", 5) == 5);
	CHECK(read(fd, buffer, sizeof(buffer)) == 5);
	CHECK(!close(fd));

	/* Closed before the name is found */

	for (int i = 0; i < 20; i++) {
		fd = open(i % 2 ? "/net/name" : "/net/unknown", O_RDWR | O_NONBLOCK);
		CHECK(fd >= 0);
		CHECK(!close(fd));
	}

	CHECK(FAILS(open("/net/unknown", O_RDWR), EHOSTUNREACH));

	/* Many at the same time, and one of them is closed before the others are connected */

	int fds[5];

	for (int i = 0; i < 5; i++) {
		fds[i] = open("/net/name", O_RDWR | O_NONBLOCK);
		CHECK(fds[i] >= 0);
	}

	CHECK(!close(fds[3]));

	for (int i = 0; i < 5; i++) {
		if (i != 3) {
			struct pollfd pfd = {.fd = fds[i], .events = POLLOUT};

			CHECK(poll(&pfd, 1, 30000) == 1 && pfd.revents == POLLOUT);
			CHECK(!close(fds[i]));
		}
	}

	return 0;
}

/* /file, /file-ro: the same file of the host, which contains "host" */

static int test_bind_file(void)
{
	char buffer[16];
	struct stat st;
	int type;

	CHECK(!stat("/file", &st) && S_ISREG(st.st_mode) && st.st_size == 4);
	CHECK(count_entries("/", "file", &type) == 1 && type == DT_REG);
	CHECK(FAILS(unlink("/file"), EBUSY));
	CHECK(FAILS(open("/file", O_RDWR | O_CREAT | O_EXCL, 0666), EEXIST));

	int fd = open("/file", O_RDWR);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "host", 4));
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(write(fd, "+more", 5) == 5);
	CHECK(!fstat(fd, &st) && st.st_size == 9);
	CHECK(pread(fd, buffer, 4, 1) == 4 && !memcmp(buffer, "ost+", 4));
	CHECK(lseek(fd, 0, SEEK_CUR) == 9);
	CHECK(!ftruncate(fd, 6));
	CHECK(lseek(fd, 0, SEEK_END) == 6);
	CHECK(!close(fd));

	fd = open("/file", O_WRONLY | O_APPEND);
	CHECK(fd >= 0);
	CHECK(write(fd, "!", 1) == 1);
	CHECK(FAILS(read(fd, buffer, 1), EBADF));
	CHECK(!close(fd));

	CHECK(has_content("/file", "host+m!"));
	CHECK(has_content("/file-ro", "host+m!"));

	CHECK(FAILS(open("/file-ro", O_RDWR), EROFS));
	CHECK(FAILS(open("/file-ro", O_WRONLY), EROFS));
	CHECK(FAILS(open("/file-ro", O_RDONLY | O_TRUNC), EROFS));

	fd = open("/file-ro", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(write(fd, "x", 1) < 0);
	CHECK(ftruncate(fd, 0) < 0);
	CHECK(!close(fd));

	/* POSIX does not say what this does, but the page of the driver does */

	fd = open("/file", O_RDONLY | O_TRUNC);
	CHECK(fd >= 0);
	CHECK(!fstat(fd, &st) && !st.st_size);
	CHECK(FAILS(write(fd, "x", 1), EBADF));
	CHECK(!close(fd));

	fd = open("/file", O_WRONLY | O_CREAT | O_TRUNC, 0666);
	CHECK(fd >= 0);
	CHECK(write(fd, "container", 9) == 9);
	CHECK(FAILS(lseek(fd, -10, SEEK_END), EINVAL));
	CHECK(lseek(fd, 100, SEEK_SET) == 100);
	CHECK(!isatty(fd) && !fsync(fd));
	struct pollfd pfd = {.fd = fd, .events = POLLOUT};
	CHECK(poll(&pfd, 1, -1) == 1 && pfd.revents == POLLOUT);
	CHECK(!close(fd));

	/* Changed with fcntl(): from now on, it writes at the end */

	fd = open("/file", O_WRONLY);
	CHECK(fd >= 0);
	CHECK(!fcntl(fd, F_SETFL, O_APPEND));
	CHECK(write(fd, "!", 1) == 1);
	CHECK(!fstat(fd, &st) && st.st_size == 10);
	CHECK(!ftruncate(fd, 9));
	CHECK(!close(fd));

	/* The host has removed the file of /gone after the container was created */

	CHECK(FAILS(open("/gone", O_RDWR | O_CREAT, 0666), ENOENT));
	CHECK(FAILS(stat("/gone", &st), ENOENT));

	return 0;
}

/* Everything is opened, and nothing is closed. /dev/null, /dev/tick, /test, /data and /net/echo */

static int test_open_all(void)
{
	static const char *const paths[] = {"/dev/null", "/dev/tick", "/test/file", "/data/data", "/net/echo"};

	for (int i = 0; i < 2; i++) {
		for (size_t j = 0; j < sizeof(paths) / sizeof(paths[0]); j++) {
			CHECK(open(paths[j], O_RDWR) >= 0);
		}
	}

	CHECK(open("/dev", O_RDONLY | O_DIRECTORY) >= 0);

	int dir = open("/data", O_RDONLY | O_DIRECTORY);
	CHECK(dir >= 0 && openat(dir, "sub/inner", O_RDONLY) >= 0);

	/* Still connecting */

	CHECK(open("/net/echo", O_RDWR | O_NONBLOCK) >= 0);

	return 0;
}

/* Each operation of test_no_memory(). They return if it worked, and leave everything as it was. */

static bool try_open(void)
{
	int fd = open("/dev/null", O_RDWR);

	return fd >= 0 && !close(fd);
}

static bool try_open_directory(void)
{
	int fd = open("/data/sub", O_RDONLY | O_DIRECTORY);

	return fd >= 0 && !close(fd);
}

static bool try_open_virtual_directory(void)
{
	int fd = open("/dev", O_RDONLY | O_DIRECTORY);

	return fd >= 0 && !close(fd);
}

static bool try_stat(void)
{
	struct stat st;

	return !stat("/data/data", &st) && !stat("/dev/null", &st);
}

static bool try_list(void)
{
	static char entries[2048];
	__wasi_size_t used;
	int fd = open("/data", O_RDONLY | O_DIRECTORY);

	if (fd < 0) {
		return false;
	}

	__wasi_errno_t error = __wasi_fd_readdir(fd, (uint8_t *)entries, sizeof(entries), 0, &used);

	close(fd);
	errno = error;

	return !error;
}

static bool try_change(void)
{
	return !mkdir("/data/new", 0777) && !rename("/data/new", "/data/newer") && !rmdir("/data/newer");
}

static bool try_vectors(void)
{
	struct iovec vectors[] = {{"ab", 2}, {"cd", 2}};
	int fd = open("/dev/null", O_RDWR);

	if (fd < 0) {
		return false;
	}

	ssize_t size = writev(fd, vectors, 2);

	close(fd);

	return size == 4;
}

static bool try_poll(void)
{
	int fd = open("/dev/null", O_RDWR);
	struct pollfd pfds[] = {{.fd = fd, .events = POLLIN}, {.fd = 1, .events = POLLOUT}};

	if (fd < 0) {
		return false;
	}

	int count = poll(pfds, 2, -1);

	close(fd);

	return count > 0;
}

static bool try_accept(void)
{
	int fd = open("/test/server", O_RDWR);
	int client = fd < 0 ? -1 : accept(fd, NULL, NULL);

	if (client >= 0) {
		send(client, "ping", 4, 0);
		close(client);
	}

	if (fd >= 0) {
		close(fd);
	}

	return client >= 0;
}

/* /test=test, /dev/null=null, /data: a directory of the host with "data", "sub/inner" and a null driver on "null".
 *
 * After writing a number to /test/fail, this allocation of memory in the host fails. A read tells if it happened. Then
 * the function fails too, or the runtime engine aborts the container. The exit code is NO_FAILURE if there are not so
 * many allocations, and NO_OPERATION if there is no operation with this number. */

#define NO_FAILURE   50
#define NO_OPERATION 51

static int test_no_memory(const char *operation, const char *number)
{
	static bool (*const operations[])(void) = {
		try_open, try_open_directory, try_open_virtual_directory, try_stat, try_list, try_change, try_vectors,
		try_poll, try_accept,
	};
	size_t index = atoi(operation);
	char failed[2] = "";

	if (index >= sizeof(operations) / sizeof(operations[0])) {
		return NO_OPERATION;
	}

	int control = open("/test/fail", O_RDWR);

	/* What is only allocated the first time does not count */

	CHECK(control >= 0 && operations[index]());
	CHECK(write(control, number, strlen(number)) == (ssize_t)strlen(number));
	errno = 0;

	bool worked = operations[index]();
	int error = errno;

	CHECK(read(control, failed, 1) == 1);
	CHECK(worked || (failed[0] == '1' && error == ENOMEM));

	/* And everything still works */

	rmdir("/data/new");
	rmdir("/data/newer");
	CHECK(operations[index]());

	return failed[0] == '1' ? 0 : NO_FAILURE;
}

/* /shared: a directory of the host with "app.conf", and /app.conf: this file. Next to the directory is "outside". */

static int test_bind_link(void)
{
	CHECK(has_content("/app.conf", "host"));
	CHECK(!unlink("/shared/app.conf"));

	/* A link that leads out of the directory */

	CHECK(!mkdir("/shared/a", 0777));
	symlink("a/../../outside", "/shared/app.conf");

	/* It does not matter if the link could be made */

	CHECK(open("/app.conf", O_RDONLY) < 0);
	CHECK(open("/app.conf", O_WRONLY | O_TRUNC) < 0);

	return 0;
}

/* /writable: an empty directory of the host. /shared: the same one, but read-only. This makes directories inside of
 * each other in the first one, and opens each of them from the last one in the second one, so the paths get longer. The
 * limit is for all of the path: if not, the one that Ocre keeps would have no end. */

static int test_bind_long_path(void)
{
	/* With the "/", each one has 51 bytes. "/shared" and 80 of them are 4087 bytes, and Ocre allows 4096. */

	static const char name[] = "a-directory-with-a-name-of-exactly-fifty-bytes----";
	const int most = 80;
	int depth = 0, opened = 0;
	int next;

	/* Each directory is in the one before. Some systems only allow short paths, so there are fewer of them. */

	int dir = open("/writable", O_RDONLY | O_DIRECTORY);

	CHECK(dir >= 0);

	while (depth <= most && !mkdirat(dir, name, 0777)) {
		next = openat(dir, name, O_RDONLY | O_DIRECTORY);
		CHECK(next >= 0 && !close(dir));
		dir = next;
		depth++;
	}

	CHECK(depth > most || (depth > 0 && errno == ENAMETOOLONG));
	CHECK(!close(dir));

	/* The same directories, but Ocre has to know their paths, because they are read-only */

	dir = open("/shared", O_RDONLY | O_DIRECTORY);
	CHECK(dir >= 0);

	while ((next = openat(dir, name, O_RDONLY | O_DIRECTORY)) >= 0) {
		CHECK(!close(dir));
		dir = next;
		opened++;
	}

	CHECK(errno == ENAMETOOLONG && opened == (depth < most ? depth : most));
	CHECK(!close(dir));

	/* The innermost one first */

	for (; depth > 0; depth--) {
		dir = open("/writable", O_RDONLY | O_DIRECTORY);
		CHECK(dir >= 0);

		for (int i = 1; i < depth; i++) {
			next = openat(dir, name, O_RDONLY | O_DIRECTORY);
			CHECK(next >= 0 && !close(dir));
			dir = next;
		}

		CHECK(!unlinkat(dir, name, AT_REMOVEDIR));
		CHECK(!close(dir));
	}

	return 0;
}

/* /dir, /ro: the same directory of the host, with "data" and "sub/inner", which contain "host". /ro/null: null */

static int test_bind_directory(void)
{
	int type;

	CHECK(has_content("/dir/data", "host"));
	CHECK(has_content("/ro/data", "host"));
	CHECK(has_content("/ro/sub/inner", "host"));
	CHECK(count_entries("/", "ro", &type) == 1 && type == DT_DIR);
	CHECK(count_entries("/ro", "data", &type) == 1 && type == DT_REG);
	CHECK(count_entries("/ro", "null", &type) == 1 && type == DT_CHR);

	/* Changes in one can be seen in the other */

	int fd = open("/dir/new", O_WRONLY | O_CREAT | O_EXCL, 0666);
	CHECK(fd >= 0);
	CHECK(write(fd, "container", 9) == 9);
	CHECK(!close(fd));
	CHECK(has_content("/ro/new", "container"));

	/* Opening */

	CHECK(FAILS(open("/ro/data", O_RDWR), EROFS));
	CHECK(FAILS(open("/ro/data", O_WRONLY), EROFS));
	CHECK(FAILS(open("/ro/data", O_RDONLY | O_TRUNC), EROFS));
	CHECK(FAILS(open("/ro/other", O_WRONLY | O_CREAT, 0666), EROFS));
	CHECK(FAILS(open("/ro/other", O_RDONLY | O_CREAT, 0666), EROFS));
	CHECK(FAILS(open("/ro/other", O_RDONLY), ENOENT));

	fd = open("/ro/data", O_RDONLY | O_CREAT, 0666);
	CHECK(fd >= 0);
	CHECK(write(fd, "x", 1) < 0);
	CHECK(ftruncate(fd, 0) < 0);
	CHECK(!close(fd));

	/* Paths */

	CHECK(FAILS(unlink("/ro/data"), EROFS));
	CHECK(FAILS(mkdir("/ro/other", 0777), EROFS));
	CHECK(FAILS(rmdir("/ro/sub"), EROFS));
	CHECK(FAILS(rename("/ro/data", "/ro/other"), EROFS));
	CHECK(FAILS(rename("/ro/data", "/dir/other"), EROFS));
	CHECK(FAILS(rename("/dir/data", "/ro/other"), EROFS));
	CHECK(FAILS(link("/ro/data", "/dir/other"), EROFS));
	CHECK(FAILS(symlink("data", "/ro/other"), EROFS));
	CHECK(FAILS(utimensat(AT_FDCWD, "/ro/data", NULL, 0), EROFS));

	/* Through directories that are open */

	int dir = open("/ro", O_RDONLY | O_DIRECTORY);
	CHECK(dir >= 0);
	int sub = openat(dir, "sub", O_RDONLY | O_DIRECTORY);
	CHECK(sub >= 0);
	fd = openat(sub, "inner", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(!close(fd));
	CHECK(FAILS(openat(sub, "inner", O_RDWR), EROFS));
	CHECK(FAILS(openat(sub, "other", O_WRONLY | O_CREAT, 0666), EROFS));
	CHECK(FAILS(unlinkat(sub, "inner", 0), EROFS));
	CHECK(!close(sub));
	CHECK(!close(dir));

	/* A virtual file is not part of the directory */

	fd = open("/ro/null", O_WRONLY);
	CHECK(fd >= 0);
	CHECK(write(fd, "x", 1) == 1);
	CHECK(!close(fd));

	return 0;
}

/* /: a read-only directory of the host, with "data" */

static int test_bind_root(void)
{
	int type;

	CHECK(has_content("/data", "host"));
	CHECK(count_entries("/", "data", &type) == 1 && type == DT_REG);
	CHECK(count_entries("/", "dev", &type) == 1 && type == DT_DIR);
	CHECK(FAILS(open("/other", O_WRONLY | O_CREAT, 0666), EROFS));
	CHECK(open("/dev/null", O_WRONLY) >= 0);

	return 0;
}

/* /dev/terminal: a terminal. The test writes to it some time after "ready". /dev/zero: the one of the host */

static int test_bind_device(void)
{
	char buffer[16] = "x";
	struct stat st;

	int fd = open("/dev/zero", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, 4) == 4 && !buffer[0] && !buffer[3]);
	CHECK(!close(fd));

	fd = open("/dev/terminal", O_RDWR | O_NONBLOCK);
	CHECK(fd >= 0);
	CHECK(!fstat(fd, &st) && S_ISCHR(st.st_mode));
	CHECK(FAILS(read(fd, buffer, 1), EAGAIN));
	CHECK(FAILS(lseek(fd, 0, SEEK_SET), ESPIPE));
	CHECK(FAILS(pread(fd, buffer, 1, 0), ESPIPE));
	CHECK(FAILS(ftruncate(fd, 0), EINVAL));
	CHECK(!isatty(fd));
	CHECK(!fcntl(fd, F_SETFL, 0));

	struct pollfd pfd = {.fd = fd, .events = POLLIN};
	CHECK(poll(&pfd, 1, 0) == 0);

	long long start = now_ms();
	CHECK(write(1, "ready", 5) == 5);
	CHECK(read(fd, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "ping", 4));
	CHECK(now_ms() - start < 700);
	CHECK(write(fd, "pong", 4) == 4);
	CHECK(!close(fd));

	return 0;
}

static int check_level(int fd, const char *expected)
{
	char buffer[8] = "";

	CHECK(pread(fd, buffer, sizeof(buffer), 0) == 2);
	CHECK(!strcmp(buffer, expected));

	return 0;
}

/* /dev/led, /dev/led-low: two outputs, and the second one is active when it is low. The test checks them at the end. */

static int test_gpio_output(void)
{
	struct stat st;
	int led = open("/dev/led/value", O_RDWR);
	int low = open("/dev/led-low/value", O_WRONLY);

	CHECK(led >= 0 && low >= 0);
	CHECK(!fstat(led, &st) && S_ISREG(st.st_mode) && st.st_size == 2);
	CHECK(!check_level(led, "0\n"));
	CHECK(write(led, "1", 1) == 1);
	CHECK(!check_level(led, "1\n"));
	CHECK(write(led, "toggle\n", 7) == 7);
	CHECK(!check_level(led, "0\n"));
	CHECK(FAILS(write(led, "2", 1), EINVAL));
	CHECK(FAILS(write(led, "10", 2), EINVAL));
	CHECK(FAILS(write(led, "a lot of text", 13), EINVAL));
	CHECK(write(led, "toggle", 6) == 6);
	CHECK(write(low, "1", 1) == 1);

	/* As with "cat" */

	CHECK(has_content("/dev/led/value", "1\n"));

	return 0;
}

/* /dev/button: an input with edge=both, and /dev/level: without it. After "ready", the test changes both of them, to 1
 * and then to 0. */

static int test_gpio_input(void)
{
	int button = open("/dev/button/edge", O_RDONLY);
	int level = open("/dev/level/value", O_RDONLY);
	struct pollfd pfds[] = {{.fd = 0, .events = POLLIN}, {.fd = button, .events = POLLIN}};
	char buffer[8] = "";

	CHECK(button >= 0 && level >= 0);
	CHECK(FAILS(open("/dev/button/edge", O_RDWR), EACCES));
	CHECK(poll(pfds, 2, 50) == 0);
	CHECK(!check_level(level, "0\n"));

	/* The interrupt wakes it up. If not, it takes one second. */

	long long start = now_ms();
	CHECK(write(1, "ready", 5) == 5);
	CHECK(read(button, buffer, sizeof(buffer)) == 2 && !strcmp(buffer, "1\n"));
	CHECK(now_ms() - start < 700);
	CHECK(!check_level(level, "1\n"));

	start = now_ms();
	CHECK(write(1, "ready", 5) == 5);
	CHECK(poll(pfds, 2, 5000) == 1 && pfds[1].revents == POLLIN);
	CHECK(now_ms() - start < 700);
	CHECK(FAILS(read(button, buffer, 1), EMSGSIZE));
	CHECK(read(button, buffer, sizeof(buffer)) == 2 && !strcmp(buffer, "0\n"));
	CHECK(poll(pfds, 2, 50) == 0);

	return 0;
}

/* /dev/led: an output. /dev/level: an input. /dev/button: with edge=falling. The first time that the test gets "ready",
 * it changes the button to 1, which does not count, and the second time to 0. */

static int test_gpio_more(void)
{
	char buffer[8] = "";
	struct stat st;
	int type;

	/* It is already configured, so it can also be opened only for reading */

	int fd = open("/dev/led/value", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(read(fd, buffer, sizeof(buffer)) == 2 && !strcmp(buffer, "0\n"));
	CHECK(read(fd, buffer, sizeof(buffer)) == 0);
	CHECK(lseek(fd, 0, SEEK_SET) == 0);
	CHECK(read(fd, buffer, 1) == 1 && buffer[0] == '0');
	CHECK(FAILS(write(fd, "1", 1), EBADF));
	CHECK(!close(fd));

	/* As with "echo" in a shell */

	FILE *file = fopen("/dev/led/value", "w");
	CHECK(file && fprintf(file, "%d\n", 1) == 2 && !fclose(file));
	CHECK(has_content("/dev/led/value", "1\n"));
	fd = open("/dev/led/value", O_RDWR);
	CHECK(fd >= 0 && FAILS(ftruncate(fd, 0), EINVAL));

	CHECK(FAILS(open("/dev/level/value", O_WRONLY), EACCES));
	fd = open("/dev/level/value", O_RDONLY);
	struct pollfd pfd = {.fd = fd, .events = POLLIN};
	CHECK(fd >= 0 && poll(&pfd, 1, -1) == 1);
	CHECK(FAILS(write(fd, "1", 1), EBADF));

	/* Each pin is a directory. This one has two files. */

	CHECK(!stat("/dev/button", &st) && S_ISDIR(st.st_mode));
	CHECK(count_entries("/dev/button", "value", &type) == 1 && type == DT_REG);
	CHECK(count_entries("/dev/button", "edge", &type) == 1 && type == DT_CHR);
	CHECK(count_entries("/dev/led", "value", &type) == 1);
	CHECK(count_entries("/dev/led", "edge", &type) == 0);
	CHECK(FAILS(open("/dev/led", O_WRONLY), EISDIR));
	CHECK(FAILS(open("/dev/led/edge", O_RDONLY), ENOENT));

	CHECK(!stat("/dev/button/edge", &st) && S_ISCHR(st.st_mode));
	fd = open("/dev/button/edge", O_RDONLY | O_NONBLOCK);
	CHECK(fd >= 0);
	CHECK(FAILS(read(fd, buffer, sizeof(buffer)), EAGAIN));
	CHECK(FAILS(lseek(fd, 0, SEEK_SET), ESPIPE));
	CHECK(FAILS(pread(fd, buffer, 2, 0), ESPIPE));
	pfd.fd = fd;
	CHECK(write(1, "ready", 5) == 5);
	CHECK(poll(&pfd, 1, 200) == 0);
	CHECK(has_content("/dev/button/value", "1\n"));
	CHECK(write(1, "ready", 5) == 5);
	CHECK(poll(&pfd, 1, 5000) == 1);

	/* Reading the level does not take the change away */

	CHECK(has_content("/dev/button/value", "0\n"));
	CHECK(poll(&pfd, 1, 0) == 1);
	CHECK(read(fd, buffer, sizeof(buffer)) == 2 && !strcmp(buffer, "0\n"));

	return 0;
}

static int count_all(const char *path)
{
	DIR *dir = opendir(path);
	int count = 0;

	while (dir && readdir(dir)) {
		count++;
	}

	if (dir) {
		closedir(dir);
	}

	return count;
}

/* /bus=messages, /topic=messages,topic=one, /ro=messages,ro, /wo=messages,wo, /other=messages,bus=other */

static int test_messages(void)
{
	char large[1025];
	char buffer[1100];
	char name[80] = "/bus/";
	struct stat st;
	int type = -1;

	/* Any valid name can be opened, also if nobody uses it, and it looks the same */

	CHECK(!stat("/bus", &st) && S_ISDIR(st.st_mode));
	CHECK(!stat("/topic", &st) && S_ISCHR(st.st_mode));
	CHECK(!stat("/bus/nobody", &st) && S_ISCHR(st.st_mode));
	CHECK(!stat("/bus/.all", &st) && S_ISCHR(st.st_mode));
	CHECK(FAILS(stat("/bus/Upper", &st), EINVAL));
	CHECK(FAILS(stat("/bus/.hidden", &st), EINVAL));
	CHECK(FAILS(open("/bus/a,b", O_RDONLY), EINVAL));
	CHECK(FAILS(open("/bus/a b", O_RDONLY | O_CREAT, 0666), EINVAL));
	CHECK(FAILS(open("/bus/one/two", O_RDONLY), ENOTDIR));
	CHECK(FAILS(open("/topic/one", O_RDONLY), ENOTDIR));
	CHECK(FAILS(open("/bus", O_WRONLY), EISDIR));
	CHECK(FAILS(open("/bus/x", O_WRONLY | O_CREAT | O_EXCL, 0666), EEXIST));
	CHECK(FAILS(unlink("/bus/one"), EBUSY));
	CHECK(FAILS(mkdir("/bus/one", 0777), EEXIST));
	memset(name + 5, 'a', 65);
	CHECK(FAILS(open(name, O_RDONLY), ENAMETOOLONG));
	name[5 + 64] = '\0';
	int longest = open(name, O_RDONLY);
	CHECK(longest >= 0);
	CHECK(count_entries("/bus", name + 5, &type) == 1 && type == DT_CHR);

	/* What is open is listed, once, also if it is only open for writing. ".all" is not a topic. */

	CHECK(!close(longest));
	CHECK(count_all("/bus") == 2);
	int one = open("/bus/one", O_RDONLY);
	int two = open("/topic", O_RDONLY | O_NONBLOCK);
	int out = open("/wo/one", O_WRONLY);
	int only_out = open("/wo/two", O_WRONLY);
	int all = open("/ro/.all", O_RDONLY);
	int other = open("/other/one", O_RDONLY | O_NONBLOCK);
	CHECK(one >= 0 && two >= 0 && out >= 0 && only_out >= 0 && all >= 0 && other >= 0);
	CHECK(count_entries("/ro", "one", &type) == 1 && type == DT_CHR);
	CHECK(count_entries("/bus", "two", &type) == 1);
	CHECK(count_all("/bus") == 4);
	CHECK(count_all("/other") == 3);
	CHECK(!close(only_out));
	CHECK(count_all("/bus") == 3);

	/* The options. Not even the names can be read with wo. */

	CHECK(FAILS(open("/ro/one", O_WRONLY), EROFS));
	CHECK(FAILS(open("/ro/one", O_RDWR), EROFS));
	CHECK(FAILS(open("/wo/one", O_RDONLY), EACCES));
	CHECK(FAILS(open("/wo/one", O_RDWR), EACCES));
	CHECK(FAILS(open("/wo/.all", O_RDONLY), ENOENT));
	CHECK(FAILS(stat("/wo/.all", &st), ENOENT));
	CHECK(FAILS(open("/bus/.all", O_WRONLY), EACCES));
	CHECK(FAILS(open("/bus/.all", O_RDWR), EACCES));
	DIR *dir = opendir("/wo");
	errno = 0;
	CHECK(!dir || (!readdir(dir) && errno == EACCES));
	CHECK(!dir || !closedir(dir));
	CHECK(FAILS(write(one, "x", 1), EBADF));
	CHECK(FAILS(read(out, buffer, 1), EBADF));

	/* One write is one message, and one read too. All the readers get it. */

	struct pollfd pfds[] = {{.fd = one, .events = POLLIN}, {.fd = out, .events = POLLIN | POLLOUT}};

	CHECK(FAILS(read(two, buffer, sizeof(buffer)), EAGAIN));
	CHECK(poll(pfds, 1, 50) == 0);
	CHECK(poll(pfds, 2, 50) == 1 && pfds[1].revents == POLLOUT);
	CHECK(write(out, "a", 1) == 1);
	CHECK(write(out, "bcd", 3) == 3);
	CHECK(poll(pfds, 1, 5000) == 1 && pfds[0].revents == POLLIN);
	CHECK(read(one, buffer, sizeof(buffer)) == 1 && buffer[0] == 'a');
	CHECK(read(one, buffer, sizeof(buffer)) == 3 && !memcmp(buffer, "bcd", 3));
	CHECK(poll(pfds, 1, 50) == 0);
	CHECK(read(two, buffer, sizeof(buffer)) == 1);
	CHECK(FAILS(read(other, buffer, sizeof(buffer)), EAGAIN));

	/* If it does not fit, it is not lost */

	CHECK(FAILS(read(two, buffer, 2), EMSGSIZE));
	CHECK(FAILS(read(two, buffer, 2), EMSGSIZE));
	pfds[0].fd = two;
	CHECK(poll(pfds, 1, 0) == 1);
	CHECK(read(two, buffer, 3) == 3 && !memcmp(buffer, "bcd", 3));
	CHECK(FAILS(read(two, buffer, 3), EAGAIN));

	/* The first line is the topic. A message can have more lines. */

	CHECK(read(all, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "one\na", 5));
	CHECK(read(all, buffer, sizeof(buffer)) == 7 && !memcmp(buffer, "one\nbcd", 7));
	out = open(name, O_WRONLY);
	CHECK(out >= 0);
	CHECK(write(out, "\nx\n", 3) == 3);
	CHECK(read(all, buffer, sizeof(buffer)) == 68 && !memcmp(buffer, name + 5, 64) &&
	      !memcmp(buffer + 64, "\n\nx\n", 4));

	/* The largest message, also with the longest name */

	memset(large, 'l', sizeof(large));
	large[1023] = 'e';
	CHECK(FAILS(write(out, large, 1025), EMSGSIZE));
	CHECK(write(out, large, 1024) == 1024);
	CHECK(FAILS(read(all, buffer, 1088), EMSGSIZE));
	CHECK(read(all, buffer, 1089) == 1089 && !memcmp(buffer + 65, large, 1024));
	CHECK(write(out, "", 0) == 0);
	CHECK(!close(out));

	/* Who sends also gets it, if it reads. Each open file has its own queue. */

	int both = open("/bus/one", O_RDWR);
	CHECK(both >= 0);
	CHECK(write(both, "mine", 4) == 4);
	CHECK(read(both, buffer, sizeof(buffer)) == 4);
	CHECK(read(one, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "mine", 4));
	CHECK(read(two, buffer, sizeof(buffer)) == 4);
	CHECK(read(all, buffer, sizeof(buffer)) == 8);

	/* Only the last 16 are kept, for each reader */

	for (int i = 0; i < 20; i++) {
		if (i == 10) {
			CHECK(read(one, buffer, sizeof(buffer)) == 1 && buffer[0] == 'a');
		}
		buffer[0] = (char)('a' + i);
		CHECK(write(both, buffer, 1) == 1);
	}
	for (int i = 4; i < 20; i++) {
		CHECK(read(one, buffer, sizeof(buffer)) == 1 && buffer[0] == 'a' + i);
		CHECK(read(two, buffer, sizeof(buffer)) == 1 && buffer[0] == 'a' + i);
		CHECK(read(all, buffer, sizeof(buffer)) == 5 && buffer[4] == 'a' + i);
	}
	CHECK(FAILS(read(two, buffer, sizeof(buffer)), EAGAIN));
	pfds[0].fd = all;
	CHECK(poll(pfds, 1, 0) == 0);

	/* With the C library: several pieces are one message */

	FILE *file = fopen("/bus/one", "r+");
	CHECK(file);
	CHECK(fprintf(file, "%s %d\n", "temperature", 21) == 15 && !fflush(file));
	CHECK(fgets(buffer, sizeof(buffer), file) && !strcmp(buffer, "temperature 21\n"));
	CHECK(read(one, buffer, sizeof(buffer)) == 15);
	CHECK(!fclose(file));

	/* Without readers, it is lost */

	/* The file /wo/one of the beginning is still open, so the topic is in the list */

	CHECK(!close(one) && !close(two) && !close(both) && !close(all));
	CHECK(count_all("/bus") == 3);
	out = open("/topic", O_WRONLY);
	CHECK(out >= 0 && write(out, "x", 1) == 1);
	one = open("/bus/one", O_RDONLY | O_NONBLOCK);
	CHECK(one >= 0 && FAILS(read(one, buffer, sizeof(buffer)), EAGAIN));

	/* The files that are still open are closed at the end */

	return 0;
}

/* Reads a message with the option lost. expected is all that it has to return. */

static int check_lost(int fd, const char *expected)
{
	char buffer[1200] = "";

	CHECK(read(fd, buffer, sizeof(buffer) - 1) == (ssize_t)strlen(expected));
	CHECK(!strcmp(buffer, expected));

	return 0;
}

static int send_letters(int fd, char first, int count)
{
	for (int i = 0; i < count; i++) {
		char letter = (char)(first + i);

		CHECK(write(fd, &letter, 1) == 1);
	}

	return 0;
}

/* /bus=messages, /lost=messages,lost, /topic=messages,topic=one,ro,lost */

static int test_messages_lost(void)
{
	char large[1024];
	char buffer[1200];
	char name[80] = "/lost/";
	int out = open("/bus/one", O_WRONLY);
	int one = open("/lost/one", O_RDWR | O_NONBLOCK);
	int topic = open("/topic", O_RDONLY | O_NONBLOCK);
	int all = open("/lost/.all", O_RDONLY | O_NONBLOCK);
	int without = open("/bus/one", O_RDONLY | O_NONBLOCK);

	CHECK(out >= 0 && one >= 0 && topic >= 0 && all >= 0 && without >= 0);
	CHECK(FAILS(open("/topic", O_WRONLY), EROFS));
	CHECK(FAILS(read(one, buffer, sizeof(buffer)), EAGAIN));

	/* Nothing is lost. The message can have more lines. */

	CHECK(write(out, "a\nb\n", 4) == 4);
	CHECK(!check_lost(one, "0\na\nb\n"));
	CHECK(!check_lost(topic, "0\na\nb\n"));
	CHECK(!check_lost(all, "one\n0\na\nb\n"));
	CHECK(!check_lost(without, "a\nb\n"));

	/* What was lost comes with the next message, and only once */

	CHECK(!send_letters(out, 'a', 16));
	CHECK(!check_lost(one, "0\na"));
	CHECK(!send_letters(out, 'q', 4));
	CHECK(!check_lost(one, "3\ne"));
	CHECK(!check_lost(one, "0\nf"));
	CHECK(!check_lost(topic, "4\ne"));
	CHECK(!check_lost(all, "one\n4\ne"));
	CHECK(!check_lost(without, "e"));

	/* Several times, also while there are still numbers in the queue */

	for (int i = 0; i < 10; i++) {
		CHECK(!send_letters(out, 'A', 1));
	}
	CHECK(!check_lost(topic, "9\no"));
	CHECK(!check_lost(without, "o"));
	CHECK(!send_letters(out, 'B', 25));
	CHECK(!check_lost(topic, "24\nK"));
	CHECK(!check_lost(topic, "0\nL"));
	CHECK(!check_lost(without, "K"));

	/* If it does not fit, the number is not lost, and it is not counted twice. The message stays the same one. */

	while (read(one, buffer, sizeof(buffer)) > 0) {
	}
	CHECK(errno == EAGAIN);
	CHECK(!send_letters(out, 'a', 20));
	CHECK(FAILS(read(one, buffer, 2), EMSGSIZE));
	CHECK(FAILS(read(one, buffer, 1), EMSGSIZE));
	CHECK(!send_letters(out, 'u', 5));
	CHECK(FAILS(read(one, buffer, 2), EMSGSIZE));
	CHECK(!check_lost(one, "8\ne"));
	CHECK(!check_lost(one, "0\nj"));

	/* The largest one */

	while (read(one, buffer, sizeof(buffer)) > 0) {
	}
	memset(large, 'l', sizeof(large));
	CHECK(write(out, large, sizeof(large)) == sizeof(large));
	CHECK(FAILS(read(one, buffer, 1025), EMSGSIZE));
	CHECK(read(one, buffer, 1026) == 1026 && !memcmp(buffer, "0\nl", 3) && buffer[1025] == 'l');
	while (read(all, buffer, sizeof(buffer)) > 0) {
	}
	memset(name + 6, 'n', 64);
	out = open(name, O_WRONLY);
	CHECK(out >= 0 && write(out, large, sizeof(large)) == sizeof(large));
	CHECK(FAILS(read(all, buffer, 1090), EMSGSIZE));
	CHECK(read(all, buffer, 1091) == 1091 && !memcmp(buffer + 64, "\n0\nl", 4));

	/* Who opens it later did not lose anything */

	int late = open("/lost/one", O_RDWR | O_NONBLOCK);
	CHECK(late >= 0 && write(late, "x", 1) == 1);
	CHECK(!check_lost(late, "0\nx"));

	return 0;
}

/* Two containers. The first one sends something, and the second one, which was already waiting, sends it back. */

static int exchange(const char *in_path, const char *out_path, bool first)
{
	char buffer[16] = "";
	int in = open(in_path, O_RDONLY);
	int out = open(out_path, O_WRONLY);

	CHECK(in >= 0 && out >= 0);
	CHECK(write(1, "ready", 5) == 5);

	long long start = now_ms();

	for (int i = 0; i < 20; i++) {
		struct pollfd pfd = {.fd = in, .events = POLLIN};
		char expected = (char)('a' + i);

		if (first) {
			CHECK(write(out, &expected, 1) == 1);
		}

		CHECK(i % 2 || poll(&pfd, 1, 5000) == 1);
		CHECK(read(in, buffer, sizeof(buffer)) == 1 && buffer[0] == expected);

		if (!first) {
			CHECK(write(out, &expected, 1) == 1);
		}
	}

	/* If who waits is not woken up, each one takes one second */

	CHECK(now_ms() - start < 5000);

	return 0;
}

static int test_messages_first(void)
{
	return exchange("/bus/b", "/bus/a", true);
}

static int test_messages_second(void)
{
	return exchange("/bus/a", "/bus/b", false);
}

/* /server=stream,name=a,server, /client=stream,name=a, /packet-server=stream,name=p,server,packet and
 * /packet-client=stream,name=p,packet */

static int test_stream(void)
{
	char buffer[64] = "";
	struct stat st;

	/* Only a server that is open can be reached, and there can only be one */

	CHECK(!stat("/client", &st) && S_ISSOCK(st.st_mode));
	CHECK(FAILS(open("/client", O_RDWR), ECONNREFUSED));
	CHECK(FAILS(open("/client", O_RDWR | O_NONBLOCK), ECONNREFUSED));
	CHECK(FAILS(open("/client/a", O_RDWR), ENOTDIR));

	int server = open("/server", O_RDWR | O_NONBLOCK);
	CHECK(server >= 0);
	CHECK(FAILS(open("/server", O_RDWR), EADDRINUSE));
	CHECK(FAILS(accept(server, NULL, NULL), EAGAIN));
	CHECK(FAILS(read(server, buffer, 1), ENOTCONN));
	CHECK(FAILS(write(server, "x", 1), ENOTCONN));
	CHECK(FAILS(shutdown(server, SHUT_RDWR), ENOTCONN));

	/* Two clients at the same time. The server can wait for new ones and for data together. */

	int clients[2], accepted[2];

	for (int i = 0; i < 2; i++) {
		struct pollfd pfds[] = {{.fd = server, .events = POLLIN},
					{.fd = i ? accepted[0] : -1, .events = POLLIN}};

		CHECK(poll(pfds, 1, 0) == 0);
		clients[i] = open("/client", O_RDWR);
		CHECK(clients[i] >= 0);
		CHECK(write(clients[i], i ? "two" : "one", 3) == 3);
		CHECK(poll(pfds, 1 + i, 5000) == 1 + i && pfds[0].revents == POLLIN);
		accepted[i] = accept(server, NULL, NULL);
		CHECK(accepted[i] >= 0);
		CHECK(!fstat(accepted[i], &st) && S_ISSOCK(st.st_mode));
	}

	CHECK(FAILS(accept(server, NULL, NULL), EAGAIN));
	CHECK(FAILS(accept(accepted[0], NULL, NULL), EINVAL));
	CHECK(recv(accepted[1], buffer, sizeof(buffer), 0) == 3 && !memcmp(buffer, "two", 3));
	CHECK(read(accepted[0], buffer, sizeof(buffer)) == 3 && !memcmp(buffer, "one", 3));
	CHECK(send(accepted[0], "a", 1, 0) == 1);
	CHECK(write(accepted[1], "b", 1) == 1);
	CHECK(read(clients[0], buffer, sizeof(buffer)) == 1 && buffer[0] == 'a');
	CHECK(read(clients[1], buffer, sizeof(buffer)) == 1 && buffer[0] == 'b');

	/* The new file does not have the flag of the server, but fcntl() works */

	CHECK(!(fcntl(accepted[0], F_GETFL) & O_NONBLOCK));
	CHECK(!fcntl(accepted[0], F_SETFL, O_NONBLOCK));
	CHECK(FAILS(read(accepted[0], buffer, sizeof(buffer)), EAGAIN));

	/* Nothing is lost if it is full. What was written is what arrives. */

	size_t written = 0, received = 0;
	ssize_t size;

	for (size_t i = 0; i < sizeof(large[0]); i++) {
		large[0][i] = (char)(i * 7 + i / 256);
	}

	while ((size = write(accepted[0], large[0] + written % 1000, 1000 - written % 1000)) > 0) {
		written += size;
	}

	CHECK(errno == EAGAIN && written >= 1000);

	while (received < written && (size = read(clients[0], large[1], 777)) > 0) {
		for (ssize_t i = 0; i < size; i++) {
			CHECK(large[1][i] == large[0][(received + i) % 1000]);
		}

		received += size;
	}

	CHECK(received == written);

	/* Only one direction ends */

	CHECK(!shutdown(clients[0], SHUT_WR));
	CHECK(FAILS(write(clients[0], "x", 1), EPIPE));
	CHECK(read(accepted[0], buffer, sizeof(buffer)) == 0);
	CHECK(write(accepted[0], "answer", 6) == 6);
	CHECK(!close(accepted[0]));
	CHECK(read(clients[0], buffer, sizeof(buffer)) == 6);
	CHECK(read(clients[0], buffer, sizeof(buffer)) == 0);
	CHECK(!close(clients[0]));

	/* The other side did not read everything. This is told once, after the data that is left. */

	CHECK(write(accepted[1], "not read", 8) == 8);
	CHECK(write(clients[1], "rest", 4) == 4);
	CHECK(!close(clients[1]));

	struct pollfd pfd = {.fd = accepted[1], .events = POLLIN | POLLOUT};

	CHECK(poll(&pfd, 1, 5000) == 1 && (pfd.revents & POLLIN));
	CHECK(FAILS(write(accepted[1], "x", 1), EPIPE));
	CHECK(read(accepted[1], buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "rest", 4));
	CHECK(FAILS(read(accepted[1], buffer, sizeof(buffer)), ECONNRESET));
	CHECK(read(accepted[1], buffer, sizeof(buffer)) == 0);
	CHECK(!close(accepted[1]));

	/* The server ends, with a client that it did not accept */

	clients[0] = open("/client", O_RDWR);
	CHECK(clients[0] >= 0);
	CHECK(!close(server));
	CHECK(FAILS(read(clients[0], buffer, sizeof(buffer)), ECONNRESET));
	CHECK(FAILS(open("/client", O_RDWR), ECONNREFUSED));

	/* Files left open are closed by Ocre */

	CHECK(open("/server", O_RDWR) >= 0);
	CHECK(open("/client", O_RDWR) >= 0);

	return 0;
}

static int test_stream_packets(void)
{
	char buffer[1024];
	struct iovec pieces[] = {{"one ", 4}, {"packet", 6}};
	int server = open("/packet-server", O_RDWR);
	int client = open("/packet-client", O_RDWR | O_NONBLOCK);
	int accepted = accept(server, NULL, NULL);

	CHECK(server >= 0 && client >= 0 && accepted >= 0);
	CHECK(writev(client, pieces, 2) == 10);
	CHECK(write(client, "a", 1) == 1);
	CHECK(FAILS(read(accepted, buffer, 9), EMSGSIZE));
	CHECK(read(accepted, buffer, sizeof(buffer)) == 10 && !memcmp(buffer, "one packet", 10));
	CHECK(read(accepted, buffer, sizeof(buffer)) == 1 && buffer[0] == 'a');
	CHECK(FAILS(write(client, large[0], 1025), EMSGSIZE));

	memset(large[0], 'x', 1024);
	CHECK(write(client, large[0], 1024) == 1024);
	CHECK(!shutdown(client, SHUT_WR));
	CHECK(read(accepted, buffer, sizeof(buffer)) == 1024 && !memcmp(buffer, large[0], 1024));
	CHECK(read(accepted, buffer, sizeof(buffer)) == 0);

	/* Both sides need the option */

	CHECK(open("/server", O_RDWR) >= 0);
	CHECK(FAILS(open("/no-packet", O_RDWR), EPROTOTYPE));
	CHECK(FAILS(open("/packet", O_RDWR), EPROTOTYPE));

	return 0;
}

/* /pipe=pipe,name=a, /ro=pipe,name=a,ro, /packet=pipe,name=p,packet */

static int test_pipe(void)
{
	char buffer[1024] = "";
	struct stat st;

	CHECK(!stat("/pipe", &st) && S_ISSOCK(st.st_mode));
	CHECK(FAILS(open("/pipe/a", O_RDWR), ENOTDIR));
	CHECK(FAILS(open("/ro", O_RDWR), EROFS));

	/* The first side does not wait for the second one. What it writes does. */

	int first = open("/pipe", O_RDWR | O_NONBLOCK);
	CHECK(first >= 0);
	CHECK(!fstat(first, &st) && S_ISSOCK(st.st_mode));
	CHECK(FAILS(accept(first, NULL, NULL), ENOTSOCK));
	CHECK(FAILS(read(first, buffer, sizeof(buffer)), EAGAIN));
	CHECK(write(first, "early", 5) == 5);

	int second = open("/pipe", O_RDWR);
	CHECK(second >= 0);
	CHECK(FAILS(open("/pipe", O_RDWR), EBUSY));
	CHECK(FAILS(open("/ro", O_RDONLY), EBUSY));
	CHECK(read(second, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "early", 5));
	CHECK(send(second, "answer", 6, 0) == 6);

	struct pollfd pfd = {.fd = first, .events = POLLIN | POLLOUT};

	CHECK(poll(&pfd, 1, 5000) == 1 && pfd.revents == (POLLIN | POLLOUT));
	CHECK(recv(first, buffer, sizeof(buffer), 0) == 6 && !memcmp(buffer, "answer", 6));

	/* Nothing is lost if it is full */

	size_t written = 0, received = 0;
	ssize_t size;

	for (size_t i = 0; i < sizeof(large[0]); i++) {
		large[0][i] = (char)(i * 7 + i / 256);
	}

	while ((size = write(first, large[0] + written % 1000, 1000 - written % 1000)) > 0) {
		written += size;
	}

	CHECK(errno == EAGAIN && written >= 1000);

	while (received < written && (size = read(second, large[1], 777)) > 0) {
		for (ssize_t i = 0; i < size; i++) {
			CHECK(large[1][i] == large[0][(received + i) % 1000]);
		}

		received += size;
	}

	CHECK(received == written);

	/* One direction ends, and then the other side leaves. There is no error for what it did not read. */

	CHECK(!shutdown(first, SHUT_WR));
	CHECK(FAILS(write(first, "x", 1), EPIPE));
	CHECK(read(second, buffer, sizeof(buffer)) == 0);
	CHECK(write(second, "rest", 4) == 4);
	CHECK(!close(second));

	/* Who comes now gets a new pipe */

	second = open("/ro", O_RDONLY | O_NONBLOCK);
	CHECK(second >= 0);
	CHECK(FAILS(read(second, buffer, sizeof(buffer)), EAGAIN));
	CHECK(read(first, buffer, sizeof(buffer)) == 4 && !memcmp(buffer, "rest", 4));
	CHECK(read(first, buffer, sizeof(buffer)) == 0);
	CHECK(!close(first));
	first = open("/pipe", O_RDWR);
	CHECK(first >= 0);
	CHECK(write(first, "again", 5) == 5);
	CHECK(read(first, buffer, sizeof(buffer)) == 0);
	CHECK(read(second, buffer, sizeof(buffer)) == 5 && !memcmp(buffer, "again", 5));
	CHECK(!close(second));
	CHECK(FAILS(write(first, "x", 1), EPIPE));

	/* Packets */

	struct iovec pieces[] = {{"one ", 4}, {"packet", 6}};

	first = open("/packet", O_RDWR | O_NONBLOCK);
	CHECK(first >= 0);
	CHECK(writev(first, pieces, 2) == 10);

	/* In memory, there is no room for both */

	CHECK(write(first, large[0], 1024) == 1024 || errno == EAGAIN);
	second = open("/packet", O_RDWR);
	CHECK(second >= 0);
	CHECK(FAILS(read(second, buffer, 9), EMSGSIZE));
	CHECK(read(second, buffer, sizeof(buffer)) == 10 && !memcmp(buffer, "one packet", 10));
	CHECK(FAILS(write(second, large[0], 1025), EMSGSIZE));

	/* Files left open are closed by Ocre */

	return 0;
}

#define PIPE_SIZE 20000

/* Both containers do the same. It does not matter which one is the first. */

static int test_pipe_side(void)
{
	int fd = open("/pipe", O_RDWR | O_NONBLOCK);
	size_t sent = 0, received = 0;
	bool ended = false;

	CHECK(fd >= 0);
	CHECK(write(1, "ready", 5) == 5);

	for (size_t i = 0; i < PIPE_SIZE; i++) {
		large[0][i] = (char)(i * 7 + i / 256);
	}

	while (sent < PIPE_SIZE || !ended) {
		struct pollfd pfd = {.fd = fd, .events = (ended ? 0 : POLLIN) | (sent < PIPE_SIZE ? POLLOUT : 0)};

		CHECK(poll(&pfd, 1, 20000) == 1);

		if (pfd.revents & POLLOUT) {
			ssize_t size = write(fd, large[0] + sent, PIPE_SIZE - sent);

			CHECK(size > 0 || errno == EAGAIN);
			sent += size > 0 ? size : 0;

			if (sent == PIPE_SIZE) {
				CHECK(!shutdown(fd, SHUT_WR));
			}
		}

		if (pfd.revents & POLLIN) {
			ssize_t size = read(fd, large[1] + received, sizeof(large[1]) - received);

			CHECK(size >= 0);
			received += size;
			ended = !size;
		}
	}

	CHECK(received == PIPE_SIZE && !memcmp(large[0], large[1], PIPE_SIZE));

	return 0;
}

#define STREAM_CLIENTS 2
#define STREAM_SIZE    20000

/* Sends back what each client sends, until its end */

static int test_stream_server(void)
{
	int server = open("/server", O_RDWR);
	struct pollfd pfds[1 + STREAM_CLIENTS] = {{.fd = server, .events = POLLIN}};
	int count = 0, ended = 0;

	CHECK(server >= 0);
	CHECK(write(1, "ready", 5) == 5);

	while (ended < STREAM_CLIENTS) {
		CHECK(poll(pfds, 1 + count, 20000) > 0);

		if (pfds[0].revents) {
			CHECK(count < STREAM_CLIENTS);
			pfds[1 + count].fd = accept(server, NULL, NULL);
			CHECK(pfds[1 + count].fd >= 0);
			pfds[1 + count].events = POLLIN;
			pfds[1 + count].revents = 0;
			count++;
		}

		for (int i = 1; i <= count; i++) {
			if (!pfds[i].revents) {
				continue;
			}

			ssize_t size = read(pfds[i].fd, large[0], 700);
			CHECK(size >= 0);

			for (ssize_t done = 0; done < size;) {
				ssize_t rc = write(pfds[i].fd, large[0] + done, size - done);
				CHECK(rc > 0);
				done += rc;
			}

			if (!size) {
				CHECK(!close(pfds[i].fd));
				pfds[i].fd = pfds[count].fd;
				pfds[i].revents = pfds[count].revents;
				pfds[count].revents = 0;
				count--;
				i--;
				ended++;
			}
		}
	}

	return 0;
}

static int test_stream_client(void)
{
	int fd = open("/client", O_RDWR | O_NONBLOCK);
	size_t sent = 0, received = 0;

	CHECK(fd >= 0);
	CHECK(write(1, "ready", 5) == 5);

	for (size_t i = 0; i < STREAM_SIZE; i++) {
		large[0][i] = (char)(i * 7 + i / 256);
	}

	while (received < STREAM_SIZE) {
		struct pollfd pfd = {.fd = fd, .events = sent < STREAM_SIZE ? POLLIN | POLLOUT : POLLIN};

		CHECK(poll(&pfd, 1, 20000) == 1);

		if (pfd.revents & POLLOUT) {
			ssize_t size = write(fd, large[0] + sent, STREAM_SIZE - sent);

			CHECK(size > 0 || errno == EAGAIN);
			sent += size > 0 ? size : 0;

			if (sent == STREAM_SIZE) {
				CHECK(!shutdown(fd, SHUT_WR));
			}
		}

		if (pfd.revents & POLLIN) {
			ssize_t size = read(fd, large[1] + received, sizeof(large[1]) - received);

			CHECK(size > 0);
			received += size;
		}
	}

	CHECK(!fcntl(fd, F_SETFL, 0));
	CHECK(read(fd, large[1] + received, 1) == 0);
	CHECK(received == STREAM_SIZE && !memcmp(large[0], large[1], STREAM_SIZE));

	return 0;
}

/* /dev/led: an output that is active when it is low. /dev/button: an input that is active when it is low, with
 * edge=both. After "ready", the test presses the button. */

static int test_gpio_name(void)
{
	char buffer[8] = "";
	int led = open("/dev/led/value", O_RDWR);
	int button = open("/dev/button/edge", O_RDONLY);

	CHECK(led >= 0 && button >= 0);
	CHECK(!check_level(led, "0\n"));
	CHECK(write(led, "1", 1) == 1);
	CHECK(write(1, "ready", 5) == 5);
	CHECK(read(button, buffer, sizeof(buffer)) == 2 && !strcmp(buffer, "1\n"));

	return 0;
}

/* /dev/regs: 8 registers of 32 bits, with their numbers. /dev/regs-ro: 8 other ones, the same, but only to read.
 * /dev/bytes: 4 registers of 8 bits. */

static int test_mmio(void)
{
	uint32_t values[8] = {0};
	struct stat st;

	int fd = open("/dev/regs", O_RDWR);
	CHECK(fd >= 0);
	CHECK(!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size == 32);
	CHECK(pread(fd, &values[0], 4, 12) == 4 && values[0] == 3);
	CHECK(pread(fd, values, 32, 0) == 32 && values[0] == 0 && values[7] == 7);
	values[0] = 0x12345678;
	CHECK(pwrite(fd, values, 4, 8) == 4);
	CHECK(pread(fd, &values[1], 4, 8) == 4 && values[1] == values[0]);

	/* Only complete registers, also if the memory of the container is not aligned */

	char *unaligned = (char *)values + 1;
	CHECK(pread(fd, unaligned, 4, 8) == 4 && !memcmp(unaligned, "\x78\x56\x34\x12", 4));
	CHECK(FAILS(pread(fd, values, 2, 0), EINVAL));
	CHECK(FAILS(pread(fd, values, 4, 2), EINVAL));
	CHECK(FAILS(pwrite(fd, values, 3, 0), EINVAL));

	/* Nothing after the end */

	CHECK(pread(fd, values, 32, 24) == 8 && values[0] == 6 && values[1] == 7);
	CHECK(pread(fd, values, 4, 32) == 0);
	CHECK(pread(fd, values, 4, 0x7ffffffffffffffc) == 0);
	CHECK(FAILS(pwrite(fd, values, 4, 32), ENOSPC));
	CHECK(FAILS(pwrite(fd, values, 4, 0x100000000), ENOSPC));

	/* With a position */

	CHECK(lseek(fd, 4, SEEK_SET) == 4);
	CHECK(read(fd, values, 4) == 4 && values[0] == 1);
	CHECK(read(fd, values, 4) == 4 && values[0] == 0x12345678);
	CHECK(FAILS(ftruncate(fd, 0), EINVAL));
	struct pollfd pfd = {.fd = fd, .events = POLLIN | POLLOUT};
	CHECK(poll(&pfd, 1, -1) == 1 && pfd.revents == (POLLIN | POLLOUT));
	CHECK(!close(fd));

	fd = open("/dev/regs-ro", O_RDONLY);
	CHECK(fd >= 0);
	CHECK(pread(fd, values, 4, 28) == 4 && values[0] == 7);
	CHECK(FAILS(pwrite(fd, values, 4, 0), EBADF));
	CHECK(FAILS(open("/dev/regs-ro", O_RDWR), EROFS));

	fd = open("/dev/bytes", O_RDWR);
	CHECK(fd >= 0);
	CHECK(pwrite(fd, "a", 1, 3) == 1);
	CHECK(FAILS(pwrite(fd, "a", 1, 4), ENOSPC));

	return 0;
}

/* /dev/led: an output. /dev/regs: the register of the port, where this pin is the first bit. */

static int test_gpio_register(void)
{
	uint32_t value = 0;
	int led = open("/dev/led/value", O_WRONLY);
	int regs = open("/dev/regs", O_RDWR);

	CHECK(led >= 0 && regs >= 0);
	CHECK(write(led, "1", 1) == 1);
	CHECK(pread(regs, &value, 4, 0) == 4 && (value & 1) == 1);
	CHECK(write(led, "0", 1) == 1);
	CHECK(pread(regs, &value, 4, 0) == 4 && (value & 1) == 0);
	value = 3;
	CHECK(pwrite(regs, &value, 4, 0) == 4);

	return 0;
}

int main(int argc, char **argv)
{
	static const struct {
		const char *name;
		int (*function)(void);
	} tests[] = {
		{"list", test_list},
		{"null", test_null},
		{"random", test_random},
		{"timer", test_timer},
		{"timerfd", test_timerfd},
		{"poll_mixed", test_poll_mixed},
		{"poll_absolute", test_poll_absolute},
		{"every_device", test_every_device},
		{"vectors", test_vectors},
		{"filesystem", test_filesystem},
		{"freopen", test_freopen},
		{"limit", test_limit},
		{"driver", test_driver},
		{"driver_poll_mixed", test_driver_poll_mixed},
		{"tcp", test_tcp},
		{"tcp_half_close", test_tcp_half_close},
		{"tcp_name", test_tcp_name},
		{"bind_file", test_bind_file},
		{"bind_directory", test_bind_directory},
		{"bind_root", test_bind_root},
		{"bind_link", test_bind_link},
		{"bind_long_path", test_bind_long_path},
		{"open_all", test_open_all},
		{"bind_device", test_bind_device},
		{"gpio_output", test_gpio_output},
		{"gpio_input", test_gpio_input},
		{"gpio_more", test_gpio_more},
		{"mmio", test_mmio},
		{"gpio_register", test_gpio_register},
		{"gpio_name", test_gpio_name},
		{"messages", test_messages},
		{"messages_lost", test_messages_lost},
		{"messages_first", test_messages_first},
		{"messages_second", test_messages_second},
		{"stream", test_stream},
		{"stream_packets", test_stream_packets},
		{"stream_server", test_stream_server},
		{"stream_client", test_stream_client},
		{"pipe", test_pipe},
		{"pipe_side", test_pipe_side},
	};

	if (argc == 3 && !strcmp(argv[1], "priority")) {
		return test_priority(argv[2]);
	}

	if (argc == 3 && !strcmp(argv[1], "network")) {
		return test_network(argv[2]);
	}

	if (argc == 3 && !strcmp(argv[1], "udp")) {
		return test_udp(!strcmp(argv[2], "told"));
	}

	if (argc == 4 && !strcmp(argv[1], "no_memory")) {
		return test_no_memory(argv[2], argv[3]);
	}

	if (argc >= 3 && !strcmp(argv[1], "wait")) {
		return test_wait(argv[2], argc > 3);
	}

	for (size_t i = 0; argc == 2 && i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (!strcmp(tests[i].name, argv[1])) {
			return tests[i].function();
		}
	}

	return 1;
}
