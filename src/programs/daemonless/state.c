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
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../ocre/util/rm_rf.h"

#include "state.h"

#define LOCK_RETRY_INTERVAL_US 1000
#define LOCK_RETRY_COUNT       1000

/* Enough for the largest numbers */
#define STATE_SIZE	       96

char *state_path(const char *dir, const char *name)
{
	char *path;

	if (asprintf(&path, "%s/%s", dir, name) < 0) {
		fprintf(stderr, "Failed to allocate memory for path\n");
		return NULL;
	}

	return path;
}

static int write_all(int fd, const uint8_t *data, size_t len)
{
	while (len) {
		ssize_t written = write(fd, data, len);
		if (written < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}

		data += written;
		len -= written;
	}

	return 0;
}

/* Replace a file at once, so nobody reads half of it */
static int replace_file(const char *dir, const char *name, const void *data, size_t len)
{
	int ret = -1;
	char *path = state_path(dir, name);
	char *new_path = NULL;

	if (!path || asprintf(&new_path, "%s.new", path) < 0) {
		new_path = NULL;
		goto finish;
	}

	/* The configuration can have secrets in the environment variables */

	int fd = open(new_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) {
		goto finish;
	}

	int rc = write_all(fd, data, len);

	if (close(fd) || rc || rename(new_path, path)) {
		unlink(new_path);
		goto finish;
	}

	ret = 0;

finish:
	if (ret) {
		fprintf(stderr, "Failed to write '%s/%s': %s\n", dir, name, strerror(errno));
	}

	free(new_path);
	free(path);

	return ret;
}

int state_write_config(const char *container_dir, const struct ocre_ipc_request *config)
{
	uint8_t *frame;
	size_t len;

	enum ocre_ipc_error error = ocre_ipc_request_encode(config, &frame, &len);
	if (error) {
		fprintf(stderr, "Failed to encode the container configuration: %s\n", ocre_ipc_strerror(error));
		return -1;
	}

	int rc = replace_file(container_dir, STATE_CONFIG_FILE, frame, len);

	free(frame);

	return rc;
}

int state_read_config(const char *container_dir, struct ocre_ipc_request *config)
{
	int ret = -1;
	size_t offset, message_len;
	uint8_t *data = NULL;
	FILE *file = NULL;
	char *path = state_path(container_dir, STATE_CONFIG_FILE);

	memset(config, 0, sizeof(*config));

	if (!path) {
		return -1;
	}

	file = fopen(path, "re");
	if (!file) {
		fprintf(stderr, "Failed to open '%s': %s\n", path, strerror(errno));
		goto finish;
	}

	data = malloc(OCRE_IPC_FRAME_MAX);
	if (!data) {
		fprintf(stderr, "Failed to allocate memory for the container configuration\n");
		goto finish;
	}

	size_t len = fread(data, 1, OCRE_IPC_FRAME_MAX, file);

	if (ocre_ipc_frame_decode(data, len, &offset, &message_len) != 1) {
		fprintf(stderr, "Invalid container configuration '%s'\n", path);
		goto finish;
	}

	enum ocre_ipc_error error = ocre_ipc_request_decode(data + offset, message_len, config);
	if (error || config->command != OCRE_IPC_CREATE_CONTAINER || !config->image) {
		fprintf(stderr, "Invalid container configuration '%s': %s\n", path,
			ocre_ipc_strerror(error ? error : OCRE_IPC_ERROR_MALFORMED));
		goto finish;
	}

	ret = 0;

finish:
	if (file) {
		fclose(file);
	}

	free(data);
	free(path);

	return ret;
}

int state_write(const char *container_dir, int lock, const struct container_state *state)
{
	char buf[STATE_SIZE] = {0};

	int len = snprintf(buf, sizeof(buf), "status=%d pid=%d exit_status=%d\n", (int)state->status, (int)state->pid,
			   state->exit_status);

	/* Always with the same size, so there is nothing left from the previous one. Nobody reads this without the
	 * lock.
	 */

	if (pwrite(lock, buf, sizeof(buf), 0) != sizeof(buf)) {
		fprintf(stderr, "Failed to write the state of the container: %s\n", strerror(errno));
		return -1;
	}

	return replace_file(container_dir, STATE_FILE, buf, len);
}

static int parse_state(int fd, struct container_state *state)
{
	int status, pid, exit_status;
	char buf[STATE_SIZE + 1] = {0};

	if (pread(fd, buf, STATE_SIZE, 0) <= 0 ||
	    sscanf(buf, "status=%d pid=%d exit_status=%d", &status, &pid, &exit_status) != 3) {
		return -1;
	}

	*state = (struct container_state){
		.status = status,
		.pid = pid,
		.exit_status = exit_status,
	};

	return 0;
}

static int read_state_file(const char *container_dir, struct container_state *state)
{
	char *path = state_path(container_dir, STATE_FILE);
	if (!path) {
		return -1;
	}

	int fd = open(path, O_RDONLY | O_CLOEXEC);

	free(path);

	if (fd < 0) {
		return -1;
	}

	int rc = parse_state(fd, state);

	close(fd);

	return rc;
}

/* The state of a container that nobody is running */
static void fix_state(struct container_state *state)
{
	if (state->status == OCRE_CONTAINER_STATUS_RUNNING) {
		/* Its process was killed, or the system has restarted. The container did not end by itself. */

		*state = (struct container_state){
			.status = OCRE_CONTAINER_STATUS_STOPPED,
			.exit_status = OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL),
		};
	}
}

int state_read_locked(const char *container_dir, struct container_state *state)
{
	if (read_state_file(container_dir, state)) {
		return -1;
	}

	fix_state(state);

	return 0;
}

int state_open_lock(const char *container_dir)
{
	char *path = state_path(container_dir, STATE_LOCK_FILE);
	if (!path) {
		return -1;
	}

	int fd = open(path, O_RDWR | O_CLOEXEC);

	free(path);

	return fd;
}

/* Test if someone holds the lock. This does not take it, so it never disturbs who is trying to. */
static bool is_locked(int fd)
{
	struct flock lock = {.l_type = F_RDLCK, .l_whence = SEEK_SET};

	return !fcntl(fd, F_OFD_GETLK, &lock) && lock.l_type == F_WRLCK;
}

int state_read(const char *container_dir, struct container_state *state)
{
	int ret = -1;
	struct container_state before;

	int fd = state_open_lock(container_dir);
	if (fd < 0) {
		return -1;
	}

	if (read_state_file(container_dir, state)) {
		goto finish;
	}

	while (!is_locked(fd)) {
		before = *state;

		if (read_state_file(container_dir, state)) {
			goto finish;
		}

		/* If it has changed, it was started or it has exited in the meantime, so check the lock again */

		if (before.status == state->status && before.pid == state->pid) {
			ret = state_read_locked(container_dir, state);
			goto finish;
		}
	}

	/* The process sets the final state just before it exits, but until then the container cannot be used */

	state->status = OCRE_CONTAINER_STATUS_RUNNING;
	ret = 0;

finish:
	close(fd);

	return ret;
}

int state_lock(const char *container_dir)
{
	struct stat opened, current;
	struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET};

	int fd = state_open_lock(container_dir);
	if (fd < 0) {
		return -1;
	}

	for (int i = 0; fcntl(fd, F_OFD_SETLK, &lock); i++) {
		if ((errno != EAGAIN && errno != EACCES) || is_locked(fd) || i >= LOCK_RETRY_COUNT) {
			errno = EBUSY;
			goto error;
		}

		/* Someone was waiting for the container to exit, and is just about to release the lock */

		usleep(LOCK_RETRY_INTERVAL_US);
	}

	/* The container could have been removed, and even created again, before we got the lock */

	char *path = state_path(container_dir, STATE_LOCK_FILE);
	if (!path) {
		goto error;
	}

	int rc = stat(path, &current);

	free(path);

	if (rc || fstat(fd, &opened) || opened.st_dev != current.st_dev || opened.st_ino != current.st_ino) {
		errno = ENOENT;
		goto error;
	}

	return fd;

error:
	rc = errno;
	close(fd);
	errno = rc;

	return -1;
}

int state_wait(int lock, struct container_state *state)
{
	struct flock flock = {.l_type = F_RDLCK, .l_whence = SEEK_SET};

	while (fcntl(lock, F_OFD_SETLKW, &flock)) {
		if (errno != EINTR) {
			return -1;
		}
	}

	/* Nobody can start the container while we hold the lock, so this is the state of this run */

	int rc = parse_state(lock, state);

	/* Do not disturb the others if the caller keeps it open */

	flock.l_type = F_UNLCK;
	fcntl(lock, F_OFD_SETLK, &flock);

	if (!rc) {
		fix_state(state);
	}

	return rc;
}

int state_remove(const char *container_dir)
{
	struct stat st;
	char *trash_dir;

	/* The ID is available as soon as the directory is renamed, and nobody sees a container without some of the
	 * files. The inode is unique, so this name is too.
	 */

	int len = strrchr(container_dir, '/') - container_dir;

	if (stat(container_dir, &st) ||
	    asprintf(&trash_dir, "%.*s/.removed-%ju-%d", len, container_dir, (uintmax_t)st.st_ino, (int)getpid()) < 0) {
		fprintf(stderr, "Failed to remove '%s': %s\n", container_dir, strerror(errno));
		return -1;
	}

	int rc = rename(container_dir, trash_dir);
	if (rc) {
		fprintf(stderr, "Failed to remove '%s': %s\n", container_dir, strerror(errno));
	} else if (rm_rf(trash_dir)) {
		fprintf(stderr, "Failed to remove all the files in '%s'\n", trash_dir);
	}

	free(trash_dir);

	return rc;
}
