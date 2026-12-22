/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <termios.h>
#include <unistd.h>

#include <ocre/output.h>

#define STREAM_COUNT	   2
#define THREAD_STACK_SIZE  (128 * 1024)
#define TARGET_POLL_MS	   100
#define FOLLOW_INTERVAL_US 100000

/* If poll() says that a pipe is writable, then this much does not block */
#define CHUNK_SIZE	   4096

struct record {
	uint32_t stream;
	uint32_t len;
};

struct ocre_output {
	pthread_t thread;
	char *path;
	char *old_path;
	int log;
	size_t log_size;
	int pipes[STREAM_COUNT];
	int targets[STREAM_COUNT];
	int event_fd;
	atomic_bool do_not_wait;
};

static char *log_path(const char *dir, const char *name)
{
	char *path;

	return asprintf(&path, "%s/%s", dir, name) < 0 ? NULL : path;
}

static void close_fd(int *fd)
{
	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

static int create_log(const char *path)
{
	return open(path, O_WRONLY | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0600);
}

static void write_log(struct ocre_output *output, int stream, const char *data, size_t len)
{
	struct record record = {.stream = stream + 1, .len = len};
	struct iovec iov[] = {{&record, sizeof(record)}, {(char *)data, len}};
	const ssize_t size = sizeof(record) + len;

	if (output->log >= 0 && output->log_size + size > OCRE_OUTPUT_FILE_MAX) {
		close_fd(&output->log);

		if (!rename(output->path, output->old_path)) {
			output->log = create_log(output->path);
			output->log_size = 0;
		}

		if (output->log < 0) {
			perror("Failed to rotate the container log");
		}
	}

	if (output->log < 0) {
		return;
	}

	/* If the disk is full, do not leave a partial record. The container goes on without a log. */

	ssize_t written = writev(output->log, iov, 2);
	if (written == size) {
		output->log_size += size;
		return;
	}

	if (written > 0 && ftruncate(output->log, output->log_size)) {
		perror("ftruncate");
	}

	close_fd(&output->log);
}

/* Returns negative if the target is gone */
static int write_target(struct ocre_output *output, int fd, const char *data, size_t len)
{
	while (len) {
		struct pollfd pfd = {.fd = fd, .events = POLLOUT};
		bool wait = !atomic_load(&output->do_not_wait);

		int rc = poll(&pfd, 1, wait ? TARGET_POLL_MS : 0);
		if (rc < 0 && errno != EINTR) {
			return -1;
		}

		if (rc <= 0) {
			if (!wait) {
				return 0;
			}
			continue;
		}

		ssize_t written = write(fd, data, len);
		if (written < 0) {
			if (errno == EINTR || errno == EAGAIN) {
				continue;
			}
			return -1;
		}

		data += written;
		len -= written;
	}

	return 0;
}

static void copy(struct ocre_output *output, int stream)
{
	char buffer[CHUNK_SIZE];

	ssize_t len = read(output->pipes[stream], buffer, sizeof(buffer));
	if (len < 0 && errno == EINTR) {
		return;
	}

	if (len <= 0) {
		close_fd(&output->pipes[stream]);
		return;
	}

	write_log(output, stream, buffer, len);

	if (output->targets[stream] >= 0 && write_target(output, output->targets[stream], buffer, len)) {
		/* Let the container know, as if it was writing to it. For example, if the user only wants the first
		 * lines.
		 */

		close_fd(&output->pipes[stream]);
	}
}

static void *output_thread(void *arg)
{
	struct ocre_output *output = arg;

	while (output->pipes[0] >= 0 || output->pipes[1] >= 0) {
		struct pollfd pfds[STREAM_COUNT];

		for (int i = 0; i < STREAM_COUNT; i++) {
			pfds[i] = (struct pollfd){.fd = output->pipes[i], .events = POLLIN};
		}

		if (poll(pfds, STREAM_COUNT, -1) < 0) {
			if (errno == EINTR) {
				continue;
			}
			perror("poll");
			break;
		}

		for (int i = 0; i < STREAM_COUNT; i++) {
			if (pfds[i].revents) {
				copy(output, i);
			}
		}
	}

	if (output->event_fd >= 0) {
		eventfd_write(output->event_fd, 1);
	}

	return NULL;
}

static void output_free(struct ocre_output *output)
{
	for (int i = 0; i < STREAM_COUNT; i++) {
		close_fd(&output->pipes[i]);
		close_fd(&output->targets[i]);
	}

	close_fd(&output->log);
	free(output->path);
	free(output->old_path);
	free(output);
}

/* Create a pseudo-terminal. Like in a pipe, the first is the end to be read. */
static int open_terminal(int ends[2])
{
	char name[64];
	struct termios attributes;

	ends[0] = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (ends[0] < 0) {
		return -1;
	}

	if (grantpt(ends[0]) || unlockpt(ends[0]) || ptsname_r(ends[0], name, sizeof(name))) {
		goto error;
	}

	ends[1] = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (ends[1] < 0) {
		goto error;
	}

	/* Do not change what the container writes. The actual terminal does it. */

	if (tcgetattr(ends[1], &attributes)) {
		goto error_end;
	}

	cfmakeraw(&attributes);

	if (tcsetattr(ends[1], TCSANOW, &attributes)) {
		goto error_end;
	}

	return 0;

error_end:
	close(ends[1]);

error:
	close(ends[0]);

	return -1;
}

/* The programs usually write their output immediately only if it goes to a terminal */
static int open_ends(int target, int ends[2])
{
	bool terminal = target == OCRE_OUTPUT_LOG_ONLY || isatty(target);

	/* The output is delayed without a terminal, but it is better than nothing */

	if (terminal && !open_terminal(ends)) {
		return 0;
	}

	return pipe2(ends, O_CLOEXEC);
}

struct ocre_output *ocre_output_start(const char *dir, const int targets[2], int pipes[2], int event_fd)
{
	pthread_attr_t attr;

	pipes[0] = -1;
	pipes[1] = -1;

	struct ocre_output *output = calloc(1, sizeof(struct ocre_output));
	if (!output) {
		return NULL;
	}

	output->log = -1;
	output->event_fd = event_fd;
	for (int i = 0; i < STREAM_COUNT; i++) {
		output->pipes[i] = -1;
		output->targets[i] = -1;
	}

	output->path = log_path(dir, "log");
	output->old_path = log_path(dir, "log.old");
	if (!output->path || !output->old_path) {
		goto error;
	}

	/* New files, so who is reading the previous ones is not disturbed */

	unlink(output->old_path);
	unlink(output->path);

	output->log = create_log(output->path);
	if (output->log < 0) {
		goto error;
	}

	for (int i = 0; i < STREAM_COUNT; i++) {
		int ends[2];

		if (targets[i] == OCRE_OUTPUT_IGNORED) {
			continue;
		}

		if (open_ends(targets[i], ends)) {
			goto error;
		}

		output->pipes[i] = ends[0];
		pipes[i] = ends[1];

		if (targets[i] >= 0) {
			output->targets[i] = fcntl(targets[i], F_DUPFD_CLOEXEC, 0);
			if (output->targets[i] < 0) {
				goto error;
			}
		}
	}

	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, THREAD_STACK_SIZE);

	int rc = pthread_create(&output->thread, &attr, output_thread, output);

	pthread_attr_destroy(&attr);

	if (!rc) {
		return output;
	}

	errno = rc;

error:
	perror("Failed to prepare the output of the container");
	close_fd(&pipes[0]);
	close_fd(&pipes[1]);
	output_free(output);

	return NULL;
}

void ocre_output_do_not_wait(struct ocre_output *output)
{
	atomic_store(&output->do_not_wait, true);
}

void ocre_output_wait(struct ocre_output *output)
{
	pthread_join(output->thread, NULL);
}

void ocre_output_free(struct ocre_output *output)
{
	output_free(output);
}

/* Reading */

struct reader {
	int fd;
	off_t offset;
	int targets[STREAM_COUNT];
};

/* Print the complete records. Returns how many, or negative on failure. */
static int print_records(struct reader *reader)
{
	int count = 0;
	struct record record;
	char buffer[CHUNK_SIZE];

	while (pread(reader->fd, &record, sizeof(record), reader->offset) == sizeof(record)) {
		if (record.stream < 1 || record.stream > STREAM_COUNT || record.len > sizeof(buffer)) {
			fprintf(stderr, "Invalid container log\n");
			return -1;
		}

		if (pread(reader->fd, buffer, record.len, reader->offset + sizeof(record)) != (ssize_t)record.len) {
			/* Still being written */

			break;
		}

		for (size_t done = 0; done < record.len;) {
			ssize_t written = write(reader->targets[record.stream - 1], buffer + done, record.len - done);
			if (written < 0 && errno != EINTR) {
				perror("Failed to write the container log");
				return -1;
			}

			done += written > 0 ? written : 0;
		}

		reader->offset += sizeof(record) + record.len;
		count++;
	}

	return count;
}

static bool same_file(int fd, int other)
{
	struct stat a, b;

	return !fstat(fd, &a) && !fstat(other, &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

/* Find the file after the current one. Returns a file descriptor, or negative if the current one is the last. */
static int open_next(const struct reader *reader, const char *path, const char *old_path)
{
	/* In this order. If the log is replaced in the meantime, then both are the same file, which is the next one. */

	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd >= 0 && reader->fd >= 0 && same_file(reader->fd, fd)) {
		close(fd);
		return -1;
	}

	int old_fd = open(old_path, O_RDONLY | O_CLOEXEC);
	if (old_fd < 0) {
		return fd;
	}

	if (reader->fd >= 0 && same_file(reader->fd, old_fd)) {
		close(old_fd);
		return fd;
	}

	/* We did not start yet, or it was replaced more than once since the last time. Then something is skipped. */

	close_fd(&fd);

	return old_fd;
}

int ocre_output_print(const char *dir, bool follow, int stdout_fd, int stderr_fd, bool (*is_running)(void *arg),
		      void *arg)
{
	int ret = -1;
	struct reader reader = {.fd = -1, .targets = {stdout_fd, stderr_fd}};
	char *path = log_path(dir, "log");
	char *old_path = log_path(dir, "log.old");

	if (!path || !old_path) {
		goto finish;
	}

	for (;;) {
		/* Ask this first, because there can be more output until it stops */

		bool running = follow && is_running(arg);

		int next = open_next(&reader, path, old_path);

		/* If there is a next file, then the current one does not grow anymore, and this gets the rest of it */

		int count = reader.fd >= 0 ? print_records(&reader) : 0;
		if (count < 0) {
			close_fd(&next);
			goto finish;
		}

		if (next >= 0) {
			close_fd(&reader.fd);
			reader.fd = next;
			reader.offset = 0;
		} else if (!count && !running) {
			break;
		} else if (!count) {
			usleep(FOLLOW_INTERVAL_US);
		}
	}

	ret = 0;

finish:
	close_fd(&reader.fd);
	free(path);
	free(old_path);

	return ret;
}
