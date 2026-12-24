/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <termios.h>
#include <unistd.h>

#include <ocre/platform/config.h>

#include "../../ocre/ocre.h"

#include "output.h"

#define LOG_FILE	   "log"
#define OLD_LOG_FILE	   "log.old"
#define FILE_MAX	   (CONFIG_OCRE_CONTAINER_LOG_SIZE / 2)

#define FOLLOW_INTERVAL_US 100000

/* If poll() says that a pipe is writable, then this much does not block */
#define CHUNK_SIZE	   4096

/* A container can write all the time, but the supervisor also has to do other things */
#define CHUNKS_PER_ROUND   16

/* The streams of the container, and the messages, which are in the log as if they were from stderr */
#define STREAM_COUNT	   2
#define MESSAGES	   2
#define INPUT_COUNT	   3

struct record {
	uint32_t stream;
	uint32_t len;
};

struct input {
	int fd;
	int target; /* Negative if there is only the log */

	/* What the target did not receive yet. Until then, nothing else is read, so the container has to wait. */
	char data[CHUNK_SIZE];
	size_t len;
	size_t sent;
};

struct ocre_output {
	const char *dir;
	int log;
	size_t log_size;
	int messages; /* The end to write to */
	bool do_not_wait;
	struct input inputs[INPUT_COUNT];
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

static void open_log(struct ocre_output *output)
{
	struct stat st;
	char *path = FILE_MAX > 0 ? log_path(output->dir, LOG_FILE) : NULL;

	if (path) {
		output->log = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
		output->log_size = output->log >= 0 && !fstat(output->log, &st) ? st.st_size : 0;

		if (output->log < 0) {
			perror("Failed to open the log of the container");
		}
	}

	free(path);
}

/* The current file becomes the old one. Who is reading them can continue. */
static void rotate_log(struct ocre_output *output)
{
	char *path = log_path(output->dir, LOG_FILE);
	char *old_path = log_path(output->dir, OLD_LOG_FILE);

	close_fd(&output->log);

	if (path && old_path && !rename(path, old_path)) {
		open_log(output);
	}

	free(path);
	free(old_path);
}

static void write_log(struct ocre_output *output, int input, const char *data, size_t len)
{
	struct record record = {.stream = input == 0 ? 1 : 2, .len = len};
	struct iovec iov[] = {{&record, sizeof(record)}, {(char *)data, len}};
	const ssize_t size = sizeof(record) + len;

	if (output->log >= 0 && output->log_size && output->log_size + size > FILE_MAX) {
		rotate_log(output);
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

static bool is_ready(int fd, short events)
{
	struct pollfd pfd = {.fd = fd, .events = events};

	return poll(&pfd, 1, 0) > 0;
}

static void end_input(struct input *input)
{
	close_fd(&input->fd);
	close_fd(&input->target);
	input->len = 0;
	input->sent = 0;
}

/* Returns true if there is nothing left to send */
static bool send_to_target(const struct ocre_output *output, struct input *input)
{
	while (input->sent < input->len) {
		if (!is_ready(input->target, POLLOUT)) {
			if (!output->do_not_wait) {
				return false;
			}

			break;
		}

		ssize_t written = write(input->target, input->data + input->sent, input->len - input->sent);
		if (written < 0 && errno != EINTR && errno != EAGAIN) {
			/* Let the container know, as if it was writing to it. For example, if the user only wants the
			 * first lines.
			 */

			end_input(input);
			return false;
		}

		input->sent += written > 0 ? written : 0;
	}

	input->len = 0;
	input->sent = 0;

	return true;
}

static void process_input(struct ocre_output *output, int i)
{
	struct input *input = &output->inputs[i];

	for (int n = 0; n < CHUNKS_PER_ROUND && input->fd >= 0; n++) {
		if (!send_to_target(output, input) || !is_ready(input->fd, POLLIN)) {
			break;
		}

		ssize_t len = read(input->fd, input->data, sizeof(input->data));
		if (len < 0 && (errno == EINTR || errno == EAGAIN)) {
			continue;
		}

		/* Nobody has the other end anymore. For a pseudo-terminal, this is an error. */

		if (len <= 0) {
			end_input(input);
			break;
		}

		write_log(output, i, input->data, len);

		if (input->target >= 0) {
			input->len = len;
		}
	}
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

struct ocre_output *ocre_output_open(const char *dir)
{
	int ends[2];

	struct ocre_output *output = calloc(1, sizeof(struct ocre_output));
	if (!output || pipe2(ends, O_CLOEXEC | O_NONBLOCK)) {
		perror("Failed to prepare the output of the container");
		free(output);
		return NULL;
	}

	output->dir = dir;
	output->log = -1;
	output->messages = ends[1];

	for (int i = 0; i < INPUT_COUNT; i++) {
		output->inputs[i].fd = i == MESSAGES ? ends[0] : -1;
		output->inputs[i].target = -1;
	}

	open_log(output);

	return output;
}

int ocre_output_get_messages_fd(const struct ocre_output *output)
{
	return output->messages;
}

void ocre_output_reset(struct ocre_output *output)
{
	char *path = log_path(output->dir, LOG_FILE);
	char *old_path = log_path(output->dir, OLD_LOG_FILE);

	close_fd(&output->log);

	if (path && old_path) {
		unlink(old_path);
		unlink(path);
	}

	free(path);
	free(old_path);
	open_log(output);
}

int ocre_output_start(struct ocre_output *output, const int targets[2], int ends[2])
{
	output->do_not_wait = false;
	ends[0] = -1;
	ends[1] = -1;

	for (int i = 0; i < STREAM_COUNT; i++) {
		int pair[2];

		if (targets[i] == OCRE_OUTPUT_IGNORED) {
			continue;
		}

		if (open_ends(targets[i], pair)) {
			goto error;
		}

		output->inputs[i].fd = pair[0];
		ends[i] = pair[1];

		if (targets[i] >= 0) {
			output->inputs[i].target = fcntl(targets[i], F_DUPFD_CLOEXEC, 0);
			if (output->inputs[i].target < 0) {
				goto error;
			}
		}
	}

	return 0;

error:
	perror("Failed to prepare the output of the container");

	for (int i = 0; i < STREAM_COUNT; i++) {
		close_fd(&ends[i]);
		end_input(&output->inputs[i]);
	}

	return -1;
}

void ocre_output_do_not_wait(struct ocre_output *output)
{
	output->do_not_wait = true;
}

bool ocre_output_is_active(const struct ocre_output *output)
{
	return output->inputs[0].fd >= 0 || output->inputs[1].fd >= 0;
}

void ocre_output_get_pfds(const struct ocre_output *output, struct pollfd pfds[OCRE_OUTPUT_PFDS])
{
	for (int i = 0; i < INPUT_COUNT; i++) {
		const struct input *input = &output->inputs[i];

		if (input->sent < input->len) {
			pfds[i] = (struct pollfd){.fd = input->target, .events = POLLOUT};
		} else {
			pfds[i] = (struct pollfd){.fd = input->fd, .events = POLLIN};
		}
	}
}

void ocre_output_process(struct ocre_output *output)
{
	for (int i = 0; i < INPUT_COUNT; i++) {
		process_input(output, i);
	}
}

void ocre_output_close(struct ocre_output *output)
{
	for (int i = 0; i < INPUT_COUNT; i++) {
		end_input(&output->inputs[i]);
	}

	close_fd(&output->messages);
	close_fd(&output->log);
	free(output);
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

/* The supervisor has the lock for as long as it exists, also while it waits to start the container again */
static bool has_supervisor(const char *dir)
{
	bool locked = false;
	char *path = log_path(dir, OCRE_CONTAINER_CONFIG_FILE);

	int fd = path ? open(path, O_RDONLY | O_CLOEXEC) : -1;
	if (fd >= 0) {
		locked = flock(fd, LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;
		close(fd);
	}

	free(path);

	return locked;
}

int ocre_output_print(const char *dir, bool follow, int stdout_fd, int stderr_fd)
{
	int ret = -1;
	struct reader reader = {.fd = -1, .targets = {stdout_fd, stderr_fd}};
	char *path = log_path(dir, LOG_FILE);
	char *old_path = log_path(dir, OLD_LOG_FILE);

	if (!path || !old_path) {
		goto finish;
	}

	for (;;) {
		/* Ask this first, because there can be more output until it stops */

		bool running = follow && has_supervisor(dir);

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
