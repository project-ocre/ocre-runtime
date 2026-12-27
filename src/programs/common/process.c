/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

/* The functions of the Ocre Library API used here are the ones of the library, and not the ones of the client. Check
 * CMakeLists.txt in this directory.
 */
#include "../../ocre/context.h"
#include "../../ocre/util/string_array.h"

#include "process.h"
#include "shared_heap.h"

/* There is a single container in the process */
static struct ocre_context *context;

static struct ocre_container *load(const struct process_params *params)
{
	void *shared_heap = NULL;

	if (ocre_util_string_array_lookup((const char **)params->config->capabilities, "ocre:shared_heap")) {
		/* The one of the library would only be for this process */

		shared_heap = ocre_shared_heap_map(params->workdir, CONFIG_OCRE_SHARED_HEAP_BUF_SIZE);
		if (!shared_heap) {
			return NULL;
		}
	}

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to prepare the process of the container\n");
		return NULL;
	}

	context = ocre_context_create(params->workdir, shared_heap, shared_heap ? CONFIG_OCRE_SHARED_HEAP_BUF_SIZE : 0,
				      false);
	if (!context) {
		return NULL;
	}

	/* The supervisor keeps who waits for a container that is not detached. Here it is always detached, because the
	 * start has to return: only then can the container be stopped and paused.
	 */

	struct ocre_container_config config = *params->config;

	config.detached = true;

	return ocre_context_load_container(context, params->id, &config, !params->is_new, params->stdio[0],
					   params->stdio[1], params->stdio[2]);
}

/* The container stays in its directory */
static void close_context(void)
{
	if (context) {
		ocre_context_close(context);
	}

	ocre_deinitialize();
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

	/* Not all the C libraries have a function for this. If it fails, the kernel is too old. */

	if (syscall(SYS_close_range, last + 1, ~0U, 0)) {
		for (int fd = last + 1; fd < sysconf(_SC_OPEN_MAX); fd++) {
			close(fd);
		}
	}
}

/* From now on, our messages are in the log of the container */
static void redirect_messages(const struct process_params *params)
{
	if (dup2(params->messages, STDOUT_FILENO) < 0 || dup2(params->messages, STDERR_FILENO) < 0) {
		perror("dup2");
	}
}

/* The supervisor sends the signal to stop the container. It is blocked in all the threads of this process, so it waits
 * until there is somebody here to receive it.
 */
static void *wait_for_signal(void *arg)
{
	int number;
	int state;
	sigset_t signals;
	struct ocre_container *container = arg;

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);

	/* Only once. When the system shuts down, it also sends the signal to this process, and not only the supervisor.
	 */

	if (!sigwait(&signals, &number)) {
		/* It must not be cancelled while it has a lock */

		pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &state);
		ocre_container_stop(container);
		pthread_setcancelstate(state, NULL);
	}

	return NULL;
}

static int run(const struct process_params *params, int messages)
{
	int ret = 1;
	struct process_message message = {.type = PROCESS_STARTED};

	/* The pipes and the terminal of the user can be closed at any time */

	signal(SIGPIPE, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);

	/* This one is only for the output in the supervisor */

	signal(SIGALRM, SIG_DFL);

	/* The runtime engine also writes to the standard output. Keep the messages in order. */

	setvbuf(stdout, NULL, _IOLBF, 0);

	if (!params->started_by_user) {
		__ocre_log_level = 1;
		redirect_messages(params);
	}

	struct ocre_container *container = load(params);

	/* Only the errors are interesting in the log. This is before the start, because a container can fail at once.
	 * If it is not detached, the messages are for who has started it, until it has ended.
	 */

	__ocre_log_level = 1;

	if (container && params->config->detached) {
		redirect_messages(params);
	}

	if (!container || ocre_container_start(container)) {
		goto finish;
	}

	if (write(messages, &message, sizeof(message)) != sizeof(message)) {
		perror("write");
	}

	message.type = PROCESS_EXITED;

	pthread_t thread;
	const bool has_thread = !pthread_create(&thread, NULL, wait_for_signal, container);
	if (!has_thread) {
		fprintf(stderr, "It is not possible to stop this container, only to kill it\n");
	}

	const int rc = ocre_container_wait(container, &message.exit_status, -1);

	redirect_messages(params);

	if (!rc && write(messages, &message, sizeof(message)) == sizeof(message)) {
		ret = 0;
	}

	if (has_thread) {
		pthread_cancel(thread);
		pthread_join(thread, NULL);
	}

finish:
	close_context();

	return ret;
}

/* Not in all the builds: these are from the coverage, and from the address sanitizer */
extern int __llvm_profile_write_file(void) __attribute__((weak));
extern void __lsan_do_leak_check(void) __attribute__((weak));

void ocre_process_end(int status)
{
	fflush(NULL);

	/* exit() would do this */

	if (__llvm_profile_write_file) {
		__llvm_profile_write_file();
	}

	if (__lsan_do_leak_check) {
		__lsan_do_leak_check();
	}

	_exit(status);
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

pid_t ocre_process_start(const struct process_params *params, int *messages)
{
	int ends[2];

	if (pipe2(ends, O_CLOEXEC)) {
		perror("pipe2");
		return -1;
	}

	const pid_t supervisor = getpid();

	pid_t pid = flush_and_fork();
	if (!pid) {
		const int keep[] = {params->stdio[0], params->stdio[1], params->stdio[2], params->messages, ends[1]};

		close_others(keep, sizeof(keep) / sizeof(keep[0]));

		/* Nobody could control the container without the supervisor. It could have ended just before this. */

		prctl(PR_SET_PDEATHSIG, SIGKILL);

		ocre_process_end(getppid() == supervisor ? run(params, ends[1]) : 1);
	}

	close(ends[1]);

	if (pid < 0) {
		close(ends[0]);
		return -1;
	}

	fcntl(ends[0], F_SETFL, O_NONBLOCK);
	*messages = ends[0];

	return pid;
}

int ocre_process_check(const char *workdir, const char *id, const struct ocre_container_config *config)
{
	int status;
	const struct process_params params = {
		.workdir = workdir,
		.id = id,
		.config = config,
		.is_new = true,
		.stdio = {-1, -1, -1},
	};

	pid_t pid = flush_and_fork();
	if (!pid) {
		int rc = load(&params) ? 0 : 1;

		close_context();
		ocre_process_end(rc);
	}

	while (pid > 0 && waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) {
			return -1;
		}
	}

	return pid > 0 && WIFEXITED(status) && !WEXITSTATUS(status) ? 0 : -1;
}
