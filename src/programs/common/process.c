/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/process_name.h>

/* The functions of the Ocre Library API used here are the ones of the library, and not the ones of the client. Check
 * CMakeLists.txt in this directory.
 */
#include "../../ocre/context.h"
#include "../../ocre/util/string_array.h"

#include "process.h"
#include "shared_heap.h"

/* What the image adds to a new container, on the way to who creates it */
#define DEVICE	'd'
#define WARNING 'w'

/* There is a single container in the process */
static struct ocre_context *context;

static struct ocre_container *load(const struct process_params *params, struct ocre_container_additions *additions,
				   struct ocre_error *error)
{
	void *shared_heap = NULL;

	if (ocre_util_string_array_lookup((const char **)params->config->capabilities, "ocre:shared_heap")) {
		/* The one of the library would only be for this process */

		shared_heap = ocre_shared_heap_map(params->workdir, CONFIG_OCRE_SHARED_HEAP_BUF_SIZE);
		if (!shared_heap) {
			/* The details are in our messages */

			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to prepare the shared heap");
			return NULL;
		}
	}

	if (ocre_initialize(NULL)) {
		fprintf(stderr, "Failed to prepare the process of the container\n");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the runtime engine");
		return NULL;
	}

	context = ocre_context_create(params->workdir, shared_heap, shared_heap ? CONFIG_OCRE_SHARED_HEAP_BUF_SIZE : 0,
				      false, error);
	if (!context) {
		return NULL;
	}

	/* The supervisor keeps who waits for a container that is not detached. Here it is always detached, because the
	 * start has to return: only then can the container be stopped and paused.
	 */

	struct ocre_container_config config = *params->config;

	config.detached = true;

	return ocre_context_load_container(context, params->id, &config, params->stdio[0], params->stdio[1],
					   params->stdio[2], params->is_new ? additions : NULL, error);
}

/* The container stays in its directory */
static void close_context(void)
{
	if (context) {
		ocre_context_close(context);
	}

	ocre_deinitialize();
}

static bool is_kept(int fd, const int *keep, int count)
{
	bool found = fd <= STDERR_FILENO;

	for (int i = 0; i < count; i++) {
		found = found || keep[i] == fd;
	}

	return found;
}

/* The limit can be more than a million, so only look at the ones that are open. Returns false if this is not possible.
 */
static bool close_listed(const int *keep, int count)
{
	const struct dirent *entry;

	DIR *dir = opendir("/proc/self/fd");
	if (!dir) {
		return false;
	}

	while ((entry = readdir(dir))) {
		const int fd = atoi(entry->d_name);

		if (fd != dirfd(dir) && !is_kept(fd, keep, count)) {
			close(fd);
		}
	}

	closedir(dir);

	return true;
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
		if (!is_kept(fd, keep, count)) {
			close(fd);
		}
	}

	/* Not all the C libraries have a function for this. If it fails, the kernel is too old. */

	if (syscall(SYS_close_range, last + 1, ~0U, 0) && !close_listed(keep, count)) {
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
		ocre_container_stop(container, NULL);
		pthread_setcancelstate(state, NULL);
	}

	return NULL;
}

static int write_all(int fd, const char *data, size_t left)
{
	while (left) {
		const ssize_t len = write(fd, data, left);

		if (len < 0 && errno != EINTR) {
			perror("write");
			return -1;
		}

		data += len > 0 ? len : 0;
		left -= len > 0 ? len : 0;
	}

	return 0;
}

/* Each one is a letter and a text, with a zero byte at the end */
static int send_texts(int messages, char type, char *const *texts)
{
	for (; texts && *texts; texts++) {
		if (write_all(messages, &type, 1) || write_all(messages, *texts, strlen(*texts) + 1)) {
			return -1;
		}
	}

	return 0;
}

/* Tell who checks a new container what its image adds. This is the last thing in the pipe. */
static int send_additions(int messages, const struct ocre_container_additions *additions)
{
	const struct process_message message = {.type = PROCESS_ADDED};

	return write_all(messages, (const char *)&message, sizeof(message)) ||
	       send_texts(messages, DEVICE, additions->devices) || send_texts(messages, WARNING, additions->warnings);
}

/* Tell the supervisor, or who checks a new container, why it does not work. This is the last thing in the pipe. */
static void send_error(int messages, const struct ocre_error *error)
{
	const struct process_message message = {.type = PROCESS_FAILED, .code = error->code};

	if (!write_all(messages, (const char *)&message, sizeof(message))) {
		write_all(messages, error->text, strlen(error->text));
	}
}

static int run(const struct process_params *params, int messages)
{
	int ret = 1;
	struct ocre_error error = {0};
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

	struct ocre_container *container = load(params, NULL, &error);

	/* Only the errors are interesting in the log. This is before the start, because a container can fail at once.
	 * If it is not detached, the messages are for who has started it, until it has ended.
	 */

	__ocre_log_level = 1;

	/* A log that is removed together with the container does not help anyone */

	const bool detached = params->config->detached;
	const bool auto_remove = params->config->auto_remove;

	if (container && detached && !auto_remove) {
		redirect_messages(params);
	}

	if (!container || ocre_container_start(container, &error)) {
		send_error(messages, &error);
		goto finish;
	}

	if (detached && auto_remove) {
		redirect_messages(params);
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

	const int rc = ocre_container_wait(container, &message.exit_status, -1, NULL);

	redirect_messages(params);

	if (!rc && write(messages, &message, sizeof(message)) == sizeof(message)) {
		ret = 0;
	}

	if (has_thread) {
		pthread_cancel(thread);
		pthread_join(thread, NULL);
	}

finish:
	ocre_error_clear(&error);
	close_context();

	return ret;
}

/* Not in all the builds: these are from the coverage, and from the address sanitizer */
extern void __gcov_dump(void) __attribute__((weak));
extern void __lsan_do_leak_check(void) __attribute__((weak));

void ocre_process_end(int status)
{
	fflush(NULL);

	/* exit() would do this */

	if (__gcov_dump) {
		__gcov_dump();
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
		const int saved_errno = errno;

		perror("fork");
		errno = saved_errno;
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

		/* The user can remove or unmount the directory where the command was typed */

		if (chdir("/")) {
			perror("chdir");
		}
	}

	return pid;
}

pid_t ocre_process_start(const struct process_params *params, int *messages)
{
	int ends[2];

	if (pipe2(ends, O_CLOEXEC)) {
		const int saved_errno = errno;

		perror("pipe2");
		errno = saved_errno;
		return -1;
	}

	const pid_t supervisor = getpid();

	pid_t pid = flush_and_fork();
	if (!pid) {
		const int keep[] = {params->stdio[0], params->stdio[1], params->stdio[2], params->messages, ends[1]};

		close_others(keep, sizeof(keep) / sizeof(keep[0]));

		/* Nobody could control the container without the supervisor. It could have ended just before this. */

		prctl(PR_SET_PDEATHSIG, SIGKILL);

		ocre_platform_set_process_name("ocre-container", "ocre: container %s (%s)", params->id,
					       params->config->image);

		ocre_process_end(getppid() == supervisor ? run(params, ends[1]) : 1);
	}

	const int saved_errno = errno;

	close(ends[1]);

	if (pid < 0) {
		close(ends[0]);
		errno = saved_errno;
		return -1;
	}

	fcntl(ends[0], F_SETFL, O_NONBLOCK);
	*messages = ends[0];

	return pid;
}

/* Get what the image adds. Returns 0 on success. */
static int read_additions(const struct process_text *text, struct ocre_container_additions *additions)
{
	for (size_t i = 0; i < text->len; i += strlen(text->text + i) + 1) {
		char ***array = text->text[i] == DEVICE ? &additions->devices : &additions->warnings;

		if (ocre_util_string_array_append(array, text->text + i + 1)) {
			return -1;
		}
	}

	return 0;
}

/* Get the answer of the process that checks a container. If something is missing, the process has crashed, and its exit
 * status tells this.
 */
static void receive_answer(int fd, struct ocre_container_additions *additions, struct ocre_error *error)
{
	ssize_t len;
	struct process_message message;
	struct process_text text = {0};

	do {
		len = read(fd, &message, sizeof(message));
	} while (len < 0 && errno == EINTR);

	if (len != sizeof(message)) {
		return;
	}

	do {
		len = ocre_process_read_text(fd, &text);
	} while (len > 0 || (len < 0 && errno == EINTR));

	if (message.type != PROCESS_ADDED) {
		ocre_process_set_error(error, message.code, &text);
	} else if (text.failed || read_additions(&text, additions)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	free(text.text);
}

int ocre_process_check(const char *workdir, const char *id, const struct ocre_container_config *config,
		       struct ocre_container_additions *additions, struct ocre_error *error)
{
	int status = 0;
	int ends[2];
	const struct process_params params = {
		.workdir = workdir,
		.id = id,
		.config = config,
		.is_new = true,
		.stdio = {-1, -1, -1},
	};

	if (pipe2(ends, O_CLOEXEC)) {
		perror("pipe2");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a pipe");
		return -1;
	}

	pid_t pid = flush_and_fork();
	if (!pid) {
		struct ocre_error problem = {0};
		struct ocre_container_additions added = {0};
		bool valid = load(&params, &added, &problem);

		close(ends[0]);

		if (!valid) {
			send_error(ends[1], &problem);
		} else if (send_additions(ends[1], &added)) {
			valid = false;
		}

		ocre_container_additions_clear(&added);
		ocre_error_clear(&problem);
		close_context();
		ocre_process_end(valid ? 0 : 1);
	}

	const int saved_errno = errno;

	close(ends[1]);

	if (pid < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a process: %s", strerror(saved_errno));
		close(ends[0]);
		return -1;
	}

	receive_answer(ends[0], additions, error);
	close(ends[0]);

	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to wait for a process: %s", strerror(errno));
			return -1;
		}
	}

	if (WIFSIGNALED(status)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The image '%s' cannot be used: the process that loads it was ended by signal %d",
			       config->image, WTERMSIG(status));
	} else if (WEXITSTATUS(status)) {
		/* It has already told why, except if it was ended by something else, such as a sanitizer */

		ocre_error_set(error, OCRE_ERROR_FAILED, "The image '%s' cannot be used", config->image);
	}

	return WIFSIGNALED(status) || WEXITSTATUS(status) || error->code ? -1 : 0;
}
