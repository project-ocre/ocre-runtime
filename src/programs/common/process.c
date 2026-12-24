/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>

/* The functions of the Ocre Library API used here are the ones of the library, and not the ones of the client. Check
 * CMakeLists.txt in the daemonless program.
 */
#include "../../ocre/context.h"
#include "../../ocre/util/string_array.h"
#include "../daemon/ocred/log_file.h"
#include "../daemon/ocred/server.h"

#include "process.h"
#include "shared_heap.h"

/* There is a single container in the process, and all this is only used there */

static struct server server = {
	.listener = -1,
	.mutex = PTHREAD_MUTEX_INITIALIZER,
	.wake = {-1, -1},
};

static struct store_entry entry;
static const char *container_id;
static struct ocre_container_config config;
static char *containers_dir;
static int previous_status;
static bool started_before;
static bool finished;

static struct container *load(const char *workdir)
{
	void *shared_heap = NULL;

	ocred_server_setup_signals();

	if (ocre_util_string_array_lookup((const char **)config.capabilities, "ocre:shared_heap")) {
		/* The one of the library would only be for this process */

		shared_heap = ocre_shared_heap_map(workdir, CONFIG_OCRE_SHARED_HEAP_BUF_SIZE);
		if (!shared_heap) {
			return NULL;
		}
	}

	if (pipe2(server.wake, O_CLOEXEC | O_NONBLOCK) || ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to prepare the process of the container\n");
		return NULL;
	}

	server.context = ocre_context_create(workdir, shared_heap, shared_heap ? CONFIG_OCRE_SHARED_HEAP_BUF_SIZE : 0);

	return server.context ? ocred_container_load(&server, container_id, &config) : NULL;
}

/* The container stays in its directory, unless it was removed */
static void close_context(void)
{
	if (server.context) {
		ocre_context_close(server.context);
	}

	ocre_deinitialize();
}

/* The result is saved before anybody is told about it */
static void container_exited(int start_result, int exit_status)
{
	/* The next clients wait until we end, and then find the result in the files */

	unlinkat(entry.dir, STORE_CONTROL_FILE, 0);
	finished = true;

	if (!start_result) {
		ocre_store_write_status(&entry, exit_status);
	} else if (started_before) {
		ocre_store_write_status(&entry, previous_status);
	} else {
		ocre_store_clear_status(&entry);
	}

	ocred_server_stop();
}

/* Close everything that was inherited, except for the standard streams and the ones in the list. This could keep other
 * things open for as long as the container runs.
 */
static void close_others(const int *keep, int count)
{
	int last = STDERR_FILENO;

	for (int i = 0; i < count; i++) {
		last = keep[i] > last ? keep[i] : last;
	}

	for (int fd = STDERR_FILENO + 1; fd < last; fd++) {
		bool found = false;

		for (int i = 0; i < count; i++) {
			found = found || keep[i] == fd;
		}

		if (!found) {
			close(fd);
		}
	}

	if (close_range(last + 1, ~0U, 0)) {
		/* The kernel is too old for this */

		for (int fd = last + 1; fd < sysconf(_SC_OPEN_MAX); fd++) {
			close(fd);
		}
	}
}

static int run(const char *workdir, int client)
{
	char control[64];
	char log[64];
	sigset_t wait_mask;

	/* Even a container that is not detached does not use our streams, but the ones in the request */

	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	if (null_fd < 0 || dup2(null_fd, STDIN_FILENO) < 0 || dup2(null_fd, STDOUT_FILENO) < 0) {
		perror("/dev/null");
		return 1;
	}

	close(null_fd);

	containers_dir = ocre_store_path(workdir, "containers");

	if (!containers_dir || ocre_store_read_config(&entry, &config)) {
		return 1;
	}

	/* The path of a socket can only have 107 characters, and the one of the working directory can be longer */

	snprintf(control, sizeof(control), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry.dir);
	snprintf(log, sizeof(log), "/proc/self/fd/%d/" STORE_LOG_FILE, entry.dir);

	if (!load(workdir) || ocred_server_listen(&server, control) || ocred_log_file_open(log, &wait_mask)) {
		goto error;
	}

	/* This is the result if we crash, or if the system restarts */

	started_before = !ocre_store_read_status(&entry, &previous_status);

	if (ocre_store_write_status(&entry, STORE_STATUS_UNKNOWN) || ocred_server_add_client(&server, client)) {
		goto error;
	}

	server.wait_mask = &wait_mask;
	server.exited = container_exited;

	/* From now on, our messages go to the same place as the output of a detached container */

	ocred_log_file_start();

	if (write(client, "", 1) != 1) {
		perror("write");
	}

	ocred_server_run(&server);

	if (ocred_containers_running(&server)) {
		/* It is not possible to free the resources in use by the container. Leave it to the operating system.
		 */

		fprintf(stderr, "The container did not exit\n");
		_exit(1);
	}

	if (finished) {
		ocred_server_drain(&server);
	} else {
		/* We were terminated, or who was going to start it is gone */

		container_exited(-1, 0);

		if (config.auto_remove) {
			ocred_container_remove(&server, server.containers);
		}
	}

	ocred_server_close(&server);
	close_context();

	ocre_container_config_clear(&config);
	free(containers_dir);

	return 0;

error:
	close_context();
	unlinkat(entry.dir, STORE_CONTROL_FILE, 0);

	if (config.auto_remove) {
		ocre_store_remove(containers_dir, container_id);
	}

	ocre_container_config_clear(&config);
	free(containers_dir);

	return 1;
}

static pid_t flush_and_fork(void)
{
	/* What is still in the buffers would be written by both processes */

	fflush(NULL);

	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
	}

	return pid;
}

pid_t ocre_process_fork(const int *keep, int count)
{
	pid_t pid = flush_and_fork();
	if (!pid) {
		close_others(keep, count);

		/* The signals of the terminal are for who started us */

		setsid();
	}

	return pid;
}

pid_t ocre_process_start(const char *workdir, const char *id, const struct store_entry *locked_entry, int client)
{
	const int keep[] = {locked_entry->dir, locked_entry->config, client};

	/* If who started the container exits, the server kills the container, unless it is detached */

	pid_t pid = ocre_process_fork(keep, sizeof(keep) / sizeof(keep[0]));
	if (pid) {
		return pid;
	}

	entry = *locked_entry;
	container_id = id;

	exit(run(workdir, client));
}

int ocre_process_check(const char *workdir, const char *id, const struct ocre_container_config *new_config)
{
	int status;

	pid_t pid = flush_and_fork();
	if (!pid) {
		container_id = id;
		config = *new_config;

		int rc = load(workdir) ? 0 : 1;

		close_context();
		exit(rc);
	}

	while (pid > 0 && waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) {
			return -1;
		}
	}

	return pid > 0 && WIFEXITED(status) && !WEXITSTATUS(status) ? 0 : -1;
}
