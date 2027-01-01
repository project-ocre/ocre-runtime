/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include <stdbool.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <time.h>
#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/platform/access.h>
#include <ocre/platform/config.h>
#include <ocre/platform/empty_input.h>
#include <ocre/platform/local.h>
#include <ocre/platform/log.h>
#include <ocre/platform/path.h>
#include <ocre/platform/stream.h>
#include <ocre/platform/terminal.h>
#include <ocre/platform/threads.h>
#include <ocre/runtime/vtable.h>

#include "ocre.h"
#include "container.h"
#include "container_files.h"
#include "container_image.h"
#include "container_store.h"
#include "context.h"
#include "log_buffer.h"
#include "oci/files.h"
#include "oci/needs.h"
#include "oci/requirements.h"
#include "restart.h"
#include "util/detach_keys.h"
#include "util/directory.h"
#include "util/line.h"
#include "util/string_array.h"
#include "volume.h"

#ifdef CONFIG_OCRE_VFS
#include "../vfs/vfs_container.h"
#endif

LOG_MODULE_REGISTER(container, CONFIG_OCRE_LOG_LEVEL);

#define LOG_FOLLOW_INTERVAL_US	100000

/* How often to look for something typed or written. This has to be longer than CONFIG_TIMESLICE_SIZE of Zephyr: each
 * time that a thread with a higher priority runs, a busy container gets a new time slice. So if this happens before its
 * end, the other containers would never run.
 */
#define ATTACH_INTERVAL_US	50000

/* How often to look if a wait is cancelled. It begins with the first one, and becomes slower. */
#define CANCEL_INTERVAL_MS	50
#define LAST_CANCEL_INTERVAL_MS 500

/* The same while the user pastes something: more can arrive before the next look than what is kept for us. This is
 * shorter than a time slice. But if another container is busy, and this one cannot run and read, its input is soon
 * full. Then we do not read anything more, and the interval is the long one again.
 */
#define PASTE_INTERVAL_MS	5

/* How many keys to read before the output of the container is shown again. Their echo is written together, because over
 * a network, each write can be a packet. A few keys have a longer echo.
 */
#define KEYS_PER_ROUND		128
#define ECHO_SIZE		(KEYS_PER_ROUND + 32)

/* How much of its input can wait for the container. Ctrl-C and the keys to leave wait behind what does not fit. */
#define INPUT_SIZE		1024

/* If the container takes nothing of its input, this is how long the next keys wait for it. After this, they are lost,
 * because Ctrl-C and the keys to leave can be behind them.
 */
#define HOLD_KEYS_MS		1000

/* For how long the keys stay in the shell if the program of the container did not ask for its input yet. If it ends
 * before this, they are for the next command, as on the other systems. Then somebody has to look for Ctrl-C.
 */
#define UNWANTED_KEYS_MS	1000

#define CTRL_C			0x03
#define CTRL_D			0x04

/* For a container that has ended, but its thread did not tell this yet */
#define EXIT_TIMEOUT_MS		1000

/* While nobody reads the output, look so often if the container has to end */
#define READER_INTERVAL_MS	100

/* How long to wait for a write() that has already begun */
#define LAST_WRITE_TIMEOUT_MS	1000

/* An output stream that is logged */
struct logged_stream {
	struct ocre_container *container;
	int number; /* 1 or 2 */
	int fd;	    /* What the container writes to. -1 if it uses another file descriptor. */
};

struct attached;

/* In the stack of the thread that waits, until the container exits. The container can be started again before that
 * thread runs, so each one has its own copy of the exit code.
 */
struct waiter {
	int exit_code;
	bool exited;
	struct waiter *next;
};

struct ocre_container {
	char *id;
	char *image;
	const struct ocre_runtime_vtable *runtime;
	pthread_mutex_t mutex;
	sem_t sem_start;
	pthread_cond_t cond_stop;
	void *runtime_context;
	pthread_t thread;
	char **argv;
	char **envp;
	struct ocre_image_files *image_files; /* NULL if the image has only a program */
	int exit_code;
	ocre_container_status_t status;
	int references;		      /* Who still uses this structure. The context is one of them. */
	int starts_at_boot;	      /* The same as in the directory: 1 or 0. Negative if it is not known. */
	struct waiter *waiting;	      /* Threads that wait for it to exit */
	struct ocre_context *context; /* NULL after it was removed */
	const char *directory;	      /* Where it is saved. NULL if it is not. */
	struct restart restart;
	int64_t start_time;	     /* In milliseconds */
	int64_t restart_time;	     /* If it is restarting */
	struct ocre_log_buffer *log; /* NULL until it is started, or if there are no logs */
	struct logged_stream logged[2];
	int writers;	   /* How many of its threads write their output now */
	int foreground[2]; /* Where the output also goes to if it is not detached. Negative if nobody waits anymore. */
	int stdin_fd;	   /* What it reads, if run_input is -1 */
	int run_input;	   /* What it reads if somebody types this. There is a new one for each run. */
	int input;	   /* Our end for this. -1 while the container does not run, and after Ctrl-D. */
	int empty_input;   /* What it reads if it is detached and has no input. -1 if it is not. */
	int own_input;	 /* What it reads if it is not detached. Check ocre_container_set_input(). -1 if it has none. */
	int typed_input; /* The same where it cannot read this itself, so who waits for it does this. -1 if not. */
	const struct ocre_container_files *input_owner; /* The client that has given the input, only to compare it */

	/* For what we write to input: whose line the container has only got in part, so that the others wait. NULL if
	 * nobody's. And when it has last taken something, in milliseconds.
	 */
	const struct attached *input_user;
	int64_t input_time;

	int files[3]; /* Only for one run, -1 for none. Check ocre_container_start_with_files(). */
	bool detached;
	bool auto_remove;  /* It removes itself after it exits */
	bool starting;	   /* Nobody has waited yet until the runtime engine is ready */
	bool restarting;   /* It has ended, but its thread waits to run it again */
	bool stopped;	   /* The user does not want it to run anymore */
	bool removing;	   /* It has ended, and is about to remove itself */
	bool thread_ended; /* It has ended, but nobody has joined its thread yet */
	bool ending;	   /* Somebody is telling it to end, so its output does not wait for a reader */
	bool interactive;  /* It reads what is typed by who is attached */
};

/* A mutex that is valid does not fail, so nobody has to decide what to do then */
static void lock(struct ocre_container *container)
{
	int rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
	}
}

static void unlock(struct ocre_container *container)
{
	int rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}
}

/* A detached container only reads what the user types in ocre_container_attach(). Without it, the input is always at
 * the end. The standard input is for the program, and for the containers that are not detached.
 */
static int open_empty_input(struct ocre_container *container)
{
	container->empty_input = ocre_platform_open_empty_input();
	if (container->empty_input < 0) {
		LOG_ERR("Failed to open the input of the container: errno=%d", errno);
	}

	return container->empty_input;
}

/* Create the input for who types it. If it fails, the container cannot run. */
static void open_input_locked(struct ocre_container *container)
{
	int ends[2];

	if (ocre_platform_local_pipe(ends, INPUT_SIZE)) {
		LOG_ERR("Failed to create the input of container '%s': errno=%d", container->id, errno);
		return;
	}

	/* The user can type more than what the container reads */

	fcntl(ends[1], F_SETFL, O_NONBLOCK);

	container->input = ends[1];
	container->run_input = ends[0];
}

/* What the container did not read is lost, as in a terminal of Linux. The next run gets a new input. */
static void close_input_locked(struct ocre_container *container)
{
	container->input_user = NULL;

	if (container->input >= 0) {
		close(container->input);
		container->input = -1;
	}

	if (container->run_input >= 0) {
		close(container->run_input);
		container->run_input = -1;
	}
}

/* They belong to the container, and only to one run */
static void close_files_locked(struct ocre_container *container)
{
	for (int i = 0; i < 3; i++) {
		if (container->files[i] >= 0) {
			close(container->files[i]);
			container->files[i] = -1;
		}
	}
}

/* After EAGAIN, wait until there is space for more output, until the container has to end, or until its output does not
 * go there anymore. The last two can be NULL. The runtime engine cannot interrupt our functions, so it waits for them.
 * Returns false if there is no space.
 */
static bool wait_for_reader(int fd, const bool *ending, const int *current)
{
	int rc;
	struct pollfd pfd = {.fd = fd, .events = POLLOUT};

	do {
		rc = poll(&pfd, 1, READER_INTERVAL_MS);
	} while ((!rc || (rc < 0 && errno == EINTR)) && !(ending && __atomic_load_n(ending, __ATOMIC_RELAXED)) &&
		 !(current && __atomic_load_n(current, __ATOMIC_SEQ_CST) != fd));

	/* If the reader is gone, the next try tells it */

	return rc > 0 && !(pfd.revents & POLLNVAL);
}

#ifdef CONFIG_OCRE_CONTAINER_LOG_IN_RAM

#define CAN_ATTACH true

#ifndef CONFIG_OCRE_CONTAINER_INPUT
/* A container that is not detached cannot read the terminal itself. So who waits for it reads the terminal, and gives
 * it to the container in the same way as for who is attached.
 */
#define CAN_TYPE_INPUT
#endif

/* Where the output goes to, next to the log. NULL if it is only in the log. The value is negative if nobody waits for
 * the container anymore. Which one it is does not change while the container runs.
 */
static const int *get_reader(const struct logged_stream *stream)
{
	const struct ocre_container *container = stream->container;

	if (container->files[stream->number] >= 0) {
		return &container->files[stream->number];
	}

	/* Somebody waits for the container, so they also want to see its output */

	return container->detached ? NULL : &container->foreground[stream->number - 1];
}

/* Without this, the runtime engine would think that there is always space */
static bool wait_for_space(void *arg, int timeout_ms)
{
	int rc;
	const struct logged_stream *stream = arg;
	struct ocre_container *container = stream->container;
	const int *const current = get_reader(stream);
	const int64_t deadline = ocre_now_ms() + timeout_ms;

	__atomic_add_fetch(&container->writers, 1, __ATOMIC_SEQ_CST);

	do {
		struct pollfd pfd = {.fd = current ? __atomic_load_n(current, __ATOMIC_SEQ_CST) : -1,
				     .events = POLLOUT};

		rc = pfd.fd < 0 ? 1 : poll(&pfd, 1, timeout_ms < READER_INTERVAL_MS ? timeout_ms : READER_INTERVAL_MS);
	} while ((!rc || (rc < 0 && errno == EINTR)) && ocre_now_ms() < deadline);

	__atomic_sub_fetch(&container->writers, 1, __ATOMIC_SEQ_CST);

	return rc;
}

/* Called from the threads of the container. Returns false if who waits for the container does not read its output. */
static bool write_output(const struct logged_stream *stream, const void *data, size_t len)
{
	const struct ocre_container *container = stream->container;
	const char *bytes = data;
	const int *const current = get_reader(stream);

	/* What goes to a file of the client is not in the log */

	if (container->log && container->files[stream->number] < 0) {
		ocre_log_buffer_write(container->log, stream->number, data, len);
	}

	while (current && len) {
		const int fd = __atomic_load_n(current, __ATOMIC_SEQ_CST);
		if (fd < 0) {
			break;
		}

		ssize_t written = write(fd, bytes, len);
		if (written < 0 && errno == EAGAIN &&
		    (wait_for_reader(fd, &container->ending, current) ||
		     __atomic_load_n(current, __ATOMIC_SEQ_CST) < 0)) {
			continue;
		}

		if (written < 0 && errno == EINTR && !__atomic_load_n(&container->ending, __ATOMIC_RELAXED)) {
			continue;
		}

		/* The container gets the error, for example that there is no space left */

		if (written <= 0) {
			return written == 0;
		}

		bytes += written;
		len -= written;
	}

	return true;
}

static bool log_output(void *arg, const void *data, size_t len)
{
	const struct logged_stream *stream = arg;
	struct ocre_container *container = stream->container;

	__atomic_add_fetch(&container->writers, 1, __ATOMIC_SEQ_CST);

	const bool ret = write_output(stream, data, len);
	const int saved_errno = errno;

	__atomic_sub_fetch(&container->writers, 1, __ATOMIC_SEQ_CST);
	errno = saved_errno;

	return ret;
}

static int open_logged_stream(struct logged_stream *stream)
{
	const struct ocre_platform_stream functions = {.write = log_output, .wait = wait_for_space, .arg = stream};

	stream->fd = ocre_platform_open_stream(&functions);
	if (stream->fd < 0) {
		LOG_ERR("Failed to open the output of the container: errno=%d", errno);
	}

	return stream->fd;
}

/* Begin a new log. Without memory for it, the container still runs. */
static void start_log(struct ocre_container *container)
{
	if (container->log) {
		ocre_log_buffer_reset(container->log);
	} else if (container->logged[0].fd >= 0 || container->logged[1].fd >= 0) {
		container->log = ocre_log_buffer_create(CONFIG_OCRE_CONTAINER_LOG_SIZE);
		if (!container->log) {
			LOG_WRN("Not enough memory for the log of container '%s'", container->id);
		}
	}
}

#else

#define CAN_ATTACH false

/* The container writes directly to our own output */
static int open_logged_stream(struct logged_stream *stream)
{
	return stream->number;
}

static void start_log(struct ocre_container *container)
{
	(void)container;
}

#endif

#ifdef CONFIG_OCRE_CONTAINER_INPUT

/* So it is possible to change it later, without changing the one of this program */
static int open_own_input(struct ocre_container *container)
{
	container->own_input = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
	if (container->own_input < 0) {
		LOG_ERR("Failed to open the input of the container: errno=%d", errno);
	}

	return container->own_input;
}

static int change_own_input(const struct ocre_container *container, int fd)
{
	const int new_fd = fd < 0 ? ocre_platform_open_empty_input() : fd;
	const int rc = dup2(new_fd, container->own_input) < 0 ? -1 : 0;

	if (rc) {
		LOG_ERR("Failed to set the input of container '%s': errno=%d", container->id, errno);
	}

	if (fd < 0 && new_fd >= 0) {
		ocre_platform_close_empty_input(new_fd);
	}

	return rc;
}

#else

static int open_own_input(struct ocre_container *container)
{
	(void)container;

	return STDIN_FILENO;
}

#endif

static void close_input(struct ocre_container *container)
{
	if (container->own_input >= 0) {
		close(container->own_input);
		container->own_input = -1;
	}

	/* If it did not start after it got them */

	close_files_locked(container);
}

static void close_log(struct ocre_container *container)
{
	for (int i = 0; i < 2; i++) {
		if (container->logged[i].fd >= 0) {
			close(container->logged[i].fd);
		}
	}

	if (container->empty_input >= 0) {
		ocre_platform_close_empty_input(container->empty_input);
	}

	ocre_log_buffer_destroy(container->log);
}

/* Changing the date of the device must not change how long we wait */
static int init_condition(pthread_cond_t *cond)
{
	pthread_condattr_t attr;

	/* Zephyr looks at it to find out if it was already initialized */

	memset(&attr, 0, sizeof(attr));

	int rc = pthread_condattr_init(&attr);
	if (rc) {
		return rc;
	}

	rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	if (!rc) {
		rc = pthread_cond_init(cond, &attr);
	}

	pthread_condattr_destroy(&attr);

	return rc;
}

static void free_container(struct ocre_container *container)
{
	close_log(container);

	int rc = pthread_mutex_destroy(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to deinitialize mutex: rc=%d", rc);
	}

	rc = sem_destroy(&container->sem_start);
	if (rc) {
		LOG_ERR("Failed to deinitialize start semaphore: rc=%d", rc);
	}

	rc = pthread_cond_destroy(&container->cond_stop);
	if (rc) {
		LOG_ERR("Failed to deinitialize stop conditional variable: rc=%d", rc);
	}

	free(container->id);
	free(container->image);
	free(container);
}

/* Unlock the container, which can be gone after this */
static void release_locked(struct ocre_container *container)
{
	const bool last = !--container->references;

	unlock(container);

	if (last) {
		free_container(container);
	}
}

static void notify_all(struct ocre_container *container)
{
	int rc = pthread_cond_broadcast(&container->cond_stop);
	if (rc) {
		LOG_WRN("Failed to broadcast conditional variable: rc=%d", rc);
	}
}

/* The runtime engine cannot stop, kill or pause a container that is not ready yet */
static int wait_until_ready_locked(struct ocre_container *container)
{
	if (!container->starting) {
		return 0;
	}

	/* The container is already running, so we cannot give up if a signal interrupts us */

	while (sem_wait(&container->sem_start)) {
		if (errno != EINTR) {
			LOG_ERR("Failed to wait on start semaphore: errno=%d", errno);
			return -1;
		}
	}

	container->starting = false;

	return 0;
}

/* Returns 0 if something could have changed before that time */
static int wait_until_locked(struct ocre_container *container, int64_t time_ms)
{
	const struct timespec deadline = {.tv_sec = time_ms / 1000, .tv_nsec = time_ms % 1000 * 1000000};

	int rc = pthread_cond_timedwait(&container->cond_stop, &container->mutex, &deadline);
	if (rc && rc != ETIMEDOUT) {
		LOG_ERR("Failed to wait on stop conditional variable: rc=%d", rc);
	}

	return rc;
}

/* Wait until it is time to start the container again. Returns false if the user does not want this anymore. */
static bool wait_for_restart_locked(struct ocre_container *container)
{
	while (!container->stopped && !wait_until_locked(container, container->restart_time)) {
	}

	container->restarting = false;

	return !container->stopped;
}

/* If the container is about to start again, it does not. Returns false if it is not. */
static bool cancel_restart_locked(struct ocre_container *container)
{
	if (!container->restarting) {
		return false;
	}

	/* Its thread is about to end. Before we know it, somebody else could already start it, and it could end and
	 * wait again. So look at each time: a container that still waits has a thread.
	 */

	while (container->restarting) {
		/* If somebody else already waits for this, the thread knows it. Two of them that wake up each other
		 * would never let it run on a system where it has a lower priority.
		 */

		if (!container->stopped) {
			container->stopped = true;
			notify_all(container);
		}

		if (pthread_cond_wait(&container->cond_stop, &container->mutex)) {
			break;
		}
	}

	return true;
}

/* Tell the exit status to who waits for it */
static void notify_waiting_locked(struct ocre_container *container)
{
	struct waiter *waiter;

	LL_FOREACH(container->waiting, waiter)
	{
		waiter->exit_code = container->exit_code;
		waiter->exited = true;
	}

	container->waiting = NULL;

	notify_all(container);
}

/* Remember what the user wants, for after a reset. This only writes to the flash if it changes. */
static int set_start_at_boot_locked(struct ocre_container *container, bool start, struct ocre_error *error)
{
	if (!container->directory || container->starts_at_boot == (int)start) {
		return 0;
	}

	if (ocre_container_store_set_restart(container->directory, start)) {
		const int saved_errno = errno;

		LOG_ERR("Failed to save if container '%s' starts after a reset: errno=%d", container->id, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to save the settings of container '%s': %s",
			       container->id, strerror(saved_errno));
		return -1;
	}

	container->starts_at_boot = start;

	return 0;
}

static void set_running_locked(struct ocre_container *container)
{
	container->status = OCRE_CONTAINER_STATUS_RUNNING;
	container->start_time = ocre_now_ms();
	container->starting = true;

	if ((container->interactive || container->typed_input >= 0) && container->files[STDIN_FILENO] < 0) {
		open_input_locked(container);
	}
}

/* The thread that waits for the container must not use the context after it has waited: somebody else could destroy the
 * context as soon as the container has ended. And nobody waits for a detached container. So the container removes
 * itself. Until then, the others see it as running.
 */
static void remove_itself_locked(struct ocre_container *container)
{
	struct ocre_context *context = container->context;

	unlock(container);
	ocre_context_container_ended(context, container);
	lock(container);

	container->removing = false;
}

/* Where the output goes to if the container is not detached. Negative for the one of this program. */
static void set_foreground_locked(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	container->foreground[0] = stdout_fd < 0 ? STDOUT_FILENO : stdout_fd;
	container->foreground[1] = stderr_fd < 0 ? STDERR_FILENO : stderr_fd;
}

/* The container goes on, but the files belong to somebody who does not wait anymore. When this returns, it does not
 * write there. Only a file that blocks and that nobody reads can take longer, and then this does not wait for it.
 */
static void leave_foreground_locked(struct ocre_container *container)
{
	const int64_t deadline = ocre_now_ms() + LAST_WRITE_TIMEOUT_MS;

	for (int i = 0; i < 2; i++) {
		__atomic_store_n(&container->foreground[i], -1, __ATOMIC_SEQ_CST);
	}

	while (__atomic_load_n(&container->writers, __ATOMIC_SEQ_CST) && ocre_now_ms() < deadline) {
		unlock(container);
		usleep(1000);
		lock(container);
	}
}

/* Decide what comes after a run */
static void container_exited(struct ocre_container *container, int result)
{
	const int64_t now = ocre_now_ms();

	if (container->starting) {
		/* Nobody needed to know when it was ready. The next time, this must not count anymore. */

		sem_trywait(&container->sem_start);
		container->starting = false;
	}

	container->exit_code = result;

	close_input_locked(container);

	/* This was only for one run. Who waited for it can be late, and then this would already be for the next one. */

	set_foreground_locked(container, -1, -1);
	close_files_locked(container);

	LOG_INF("Container '%s' exited. Result is = %d", container->id, result);

	if (container->auto_remove) {
		container->status = OCRE_CONTAINER_STATUS_RUNNING;
		container->removing = true;
	} else if (!container->stopped && ocre_restart_next(&container->restart, result, now - container->start_time)) {
		LOG_INF("Container '%s' starts again in %d ms", container->id, container->restart.delay_ms);

		container->status = OCRE_CONTAINER_STATUS_EXITED;
		container->restarting = true;
		container->restart_time = now + container->restart.delay_ms;
		notify_waiting_locked(container);
	}
}

/* Do what comes after a run. Returns true if the container runs again. Then the mutex is not locked anymore. */
static bool next_step_locked(struct ocre_container *container)
{
	bool runs = false;

	if (container->removing) {
		remove_itself_locked(container);
	} else if (container->restarting) {
		runs = wait_for_restart_locked(container);
	}

	if (runs) {
		set_running_locked(container);
		unlock(container);
	}

	return runs;
}

static int run_container(struct ocre_container *container)
{
	const int file = container->files[STDIN_FILENO];
	const bool typed = container->interactive || container->typed_input >= 0;
	const int stdin_fd = file >= 0 ? file : typed ? container->run_input : container->stdin_fd;

	if (stdin_fd < 0) {
		/* Somebody could wait until the runtime engine is ready */

		sem_post(&container->sem_start);

		return OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0);
	}

	return container->runtime->thread_execute(container->runtime_context, stdin_fd, &container->sem_start);
}

/* The same thread does all the runs of a container, until the user has to start it again. So a restart does not need
 * memory for a second stack while the first one still exists.
 */
static void *container_thread(void *arg)
{
	bool runs = true;
	struct ocre_container *container = arg;

	/* Writing to a closed connection or pipe only fails with EPIPE in this thread, and in the ones that the
	 * container creates. Otherwise, the signal would end the whole process.
	 */

	sigset_t signals;
	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &signals, NULL);

	/* The first time, ocre_container_start() has the mutex until the runtime engine is ready */

	while (runs) {
		/* Only the program of the container has the lower priority. The rest is work of Ocre, and who waits for
		 * the container needs it.
		 */

		const int priority = ocre_platform_lower_priority();
		const int result = run_container(container);

		ocre_platform_set_priority(priority);

		lock(container);

		container_exited(container, result);

		runs = next_step_locked(container);
	}

	if (container->status != OCRE_CONTAINER_STATUS_UNKNOWN) {
		/* After this, somebody can wait for this thread with the mutex locked, so do not lock it again */

		container->status = container->stopped ? OCRE_CONTAINER_STATUS_STOPPED : OCRE_CONTAINER_STATUS_EXITED;
		container->thread_ended = true;
	}

	/* If it was removed, its ID can already be used again */

	notify_waiting_locked(container);

	release_locked(container);

	return NULL;
}

static ocre_container_status_t ocre_container_status_locked(struct ocre_container *container)
{
	if (container->thread_ended) {
		/* Need to join the thread to clean up resources.
		 * pthread_join should not block here because the thread already exited.
		 * Here is the only place where we should call pthread_join. The context does it for a container that
		 * has removed itself.
		 *
		 * If we later have pthread_join somewhere else, we should not have it here.
		 */

		int rc = pthread_join(container->thread, NULL);
		if (rc) {
			LOG_ERR("Failed to join thread: rc=%d", rc);
			return OCRE_CONTAINER_STATUS_UNKNOWN;
		}

		container->thread_ended = false;
	}

	return container->status;
}

/* Copy a path or a value to a device. Returns the end. */
static char *put_escaped(char *out, const char *text, size_t len)
{
	for (; len; len--) {
		if (strchr("\\=,", *text)) {
			*out++ = '\\';
		}

		*out++ = *text++;
	}

	*out = '\0';

	return out;
}

/* Find the first delimiter that has no '\\' before it, or the end */
static const char *find_delimiter(const char *text, char delimiter)
{
	while (*text && *text != delimiter) {
		text += text[0] == '\\' && text[1] ? 2 : 1;
	}

	return text;
}

/* Copy a path or a value of a device, up to the delimiter or the end. Returns what follows it. */
static const char *get_unescaped(char *out, const char *text, char delimiter)
{
	while (*text && *text != delimiter) {
		text += text[0] == '\\' && text[1] ? 1 : 0;
		*out++ = *text++;
	}

	*out = '\0';

	return text;
}

/* Remove ".", ".." and repeated '/' from an absolute path. Fails if it goes above the root. */
static int normalize(char *path)
{
	char *out = path;

	/* What is written is always shorter than what was read */

	for (const char *in = path + strspn(path, "/"); *in; in += strspn(in, "/")) {
		const size_t len = strcspn(in, "/");

		if (len == 2 && !strncmp(in, "..", 2)) {
			if (out == path) {
				return -1;
			}

			while (*--out != '/') {
			}
		} else if (len != 1 || *in != '.') {
			*out++ = '/';
			memmove(out, in, len);
			out += len;
		}

		in += len;
	}

	if (out == path) {
		*out++ = '/';
	}

	*out = '\0';

	return 0;
}

/* The runtime engine would fail later, but it does not tell why. The permissions can change, so this is also checked
 * each time that a process loads the container to start it. If the directory does not exist, somebody else tells it.
 */
static bool may_read(const char *source, struct ocre_error *error)
{
	char user[64];
	struct stat st;
	const bool allowed = (!stat(source, &st) && !S_ISDIR(st.st_mode)) ||
			     ocre_platform_may_read_directory(source, user, sizeof(user));

	if (!allowed) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The user '%s' cannot read '%s'", user, source);
	}

	return allowed;
}

static int check_mount(const char *mount, struct ocre_error *error)
{
	const char *problem = ocre_check_mount(mount);
	if (problem) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid mount format: '%s': %s", mount, problem);
		return -1;
	}

	char *source = strdup(mount);
	if (!source) {
		LOG_ERR("Failed to allocate memory for mount");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	/* The check above only knows the text "/", but there are other ways to write it */

	char *path = strchr(source, ':');

	*path++ = '\0';
	path[strcspn(path, ":")] = '\0';

	if (!normalize(path) && !strcmp(path, "/")) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid mount format: '%s': destination must not be '/'",
			       mount);
		free(source);
		return -1;
	}

	if (mount[0] != '/') {
		/* A volume, which is in the working directory */

		free(source);
		return 0;
	}

	const bool allowed = may_read(source, error);

	free(source);

	return allowed ? 0 : -1;
}

/* Get a device with its path in the shortest form. Then the length is the one of the path with the '=', so that it can
 * be compared with others.
 */
static char *normalize_device(const char *device, size_t *path_len, struct ocre_error *error)
{
	char *normalized = NULL;
	char *path = malloc(strlen(device) + 1);

	if (!path) {
		LOG_ERR("Failed to allocate memory for the path of a device");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	const char *driver = get_unescaped(path, device, '=');

	if (normalize(path)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The path of '%s' is outside of the root directory", device);
		goto finish;
	}

	normalized = malloc(2 * strlen(path) + strlen(driver) + 1);
	if (normalized) {
		char *end = put_escaped(normalized, path, strlen(path));

		strcpy(end, driver);
		*path_len = end - normalized + 1;
	} else {
		LOG_ERR("Failed to allocate memory for a device");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

finish:
	free(path);

	return normalized;
}

/* Only Ocre uses this driver, because it knows what is in the image */
static bool is_image_device(const char *device)
{
	static const char name[] = "=image";

	device = find_delimiter(device, '=');

	return !strncmp(device, name, strlen(name)) && (!device[strlen(name)] || device[strlen(name)] == ',');
}

/* Get the source of the driver bind, to be freed. The options can have any order. NULL for another driver, or with
 * ENOMEM in errno.
 */
static char *get_bind_source(const char *driver, bool *read_only)
{
	static const char name[] = "bind";
	static const char option_name[] = "src=";
	char *source = NULL;

	errno = 0;

	if (strncmp(driver, name, strlen(name))) {
		return NULL;
	}

	char *option = malloc(strlen(driver) + 1);
	int saved_errno = option ? 0 : ENOMEM;

	for (const char *rest = driver + strlen(name); option && *rest == ',';) {
		rest = get_unescaped(option, rest + 1, ',');

		if (!strcmp(option, "ro") || !strcmp(option, "ro=")) {
			*read_only = true;
		} else if (!source && !strncmp(option, option_name, strlen(option_name))) {
			source = strdup(option + strlen(option_name));
			saved_errno = source ? 0 : ENOMEM;
		}
	}

	free(option);
	errno = saved_errno;

	return source;
}

/* Check the source of a directory or file of the host. The runtime engine only needs it when the container starts, but
 * the user has to know about a mistake now.
 */
static bool has_source(const char *driver, struct ocre_error *error)
{
	struct stat st;
	bool read_only = false;
	char *source = get_bind_source(driver, &read_only);

	if (!source && errno != ENOMEM) {
		return true;
	}

	if (!source) {
		LOG_ERR("Failed to allocate memory for the source of a mount");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return false;
	}

	/* On Zephyr, stat() does not work for "/" */

	const bool exists = !strcmp(source, "/") || !stat(source, &st);
	if (!exists) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot use '%s': %s", source, strerror(errno));
	}

	const bool allowed = exists && may_read(source, error);

	free(source);

	return allowed;
}

/* Add a device to a list that has enough room. Each path can only be used once. later is for a source that does not
 * have to exist yet.
 */
static int add_device(char **devices, const char *device, bool later, struct ocre_error *error)
{
	size_t len = 0;
	char *normalized = normalize_device(device, &len, error);

	if (!normalized) {
		return -1;
	}

	if (!later && !has_source(normalized + len, error)) {
		free(normalized);
		return -1;
	}

	for (; *devices; devices++) {
		if (!strncmp(*devices, normalized, len)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Something else is mounted on '%.*s'", (int)len - 1,
				       normalized);
			free(normalized);
			return -1;
		}
	}

	*devices = normalized;

	return 0;
}

/* The same for a list that has to become longer */
static int append_device(char ***devices, const char *device, bool later, struct ocre_error *error)
{
	const size_t size = ocre_util_string_array_size((const char **)*devices);
	char **larger = realloc(*devices, (size + 1) * sizeof(char *));

	if (!larger) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	*devices = larger;
	larger[size] = NULL;

	return add_device(larger, device, later, error);
}

/* Add a directory or a file of the host, with the driver "bind" */
static int add_bind(char **devices, const char *path, size_t path_len, const char *source, bool read_only, bool later,
		    struct ocre_error *error)
{
	int rc = -1;
	char *device = NULL;

	/* It is relative if it is in the working directory, and this one is relative */

	char *absolute = ocre_platform_absolute_path(source);

	if (absolute) {
		device = malloc(2 * (path_len + strlen(absolute)) + sizeof("=bind,src=,ro"));
	}

	if (device) {
		char *end = put_escaped(device, path, path_len);

		end += sprintf(end, "=bind,src=");
		strcpy(put_escaped(end, absolute, strlen(absolute)), read_only ? ",ro" : "");

		rc = add_device(devices, device, later, error);
	} else {
		const int saved_errno = errno;

		LOG_ERR("Failed to prepare the mount of '%s': errno=%d", source, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot use '%s': %s", source, strerror(saved_errno));
	}

	free(device);
	free(absolute);

	return rc;
}

/* Get the real path of what the driver "bind" uses for this device. NULL with 0 in errno if it is another driver, or if
 * there is nothing yet.
 */
static char *get_real_source(const char *device, bool *read_only)
{
	const char *driver = find_delimiter(device, '=');
	char *source = get_bind_source(*driver ? driver + 1 : driver, read_only);

	if (!source) {
		return NULL;
	}

	char *real = ocre_platform_real_path(source);
	const int real_errno = real || errno != ENOMEM ? 0 : ENOMEM;

	free(source);
	errno = real_errno;

	return real;
}

/* Get what follows the directory in the path of something inside of it, with its first '/'. NULL if it is not inside.
 */
static const char *get_inside(const char *path, const char *directory)
{
	const size_t len = strcmp(directory, "/") ? strlen(directory) : 0;

	return !strncmp(path, directory, len) && path[len] == '/' && path[len + 1] ? path + len : NULL;
}

/* If the path of a device is the one of another device and what follows it. Returns negative without memory. */
static int is_mounted_inside(const char *device, const char *other, const char *rest)
{
	char *path = malloc(strlen(device) + 1);
	char *expected = malloc(strlen(other) + strlen(rest) + 1);
	int ret = -1;

	if (path && expected) {
		get_unescaped(path, device, '=');
		get_unescaped(expected, other, '=');
		strcpy(strcmp(expected, "/") ? expected + strlen(expected) : expected, rest);
		ret = !strcmp(path, expected);
	}

	free(path);
	free(expected);

	return ret;
}

/* Tell the user if the container can change a read-only device, or a part of it, in another one that is not */
static int compare_read_only(const char *device, const char *source, const char *other, const char *other_source,
			     char ***warnings)
{
	const bool same = !strcmp(source, other_source);
	const char *part = get_inside(other_source, source);

	if (!same && !part && !get_inside(source, other_source)) {
		return 0;
	}

	/* A directory with write access in a read-only one is usual. At its own place, this is what the user wants. */

	const int expected = part ? is_mounted_inside(other, device, part) : 0;

	if (expected) {
		return expected < 0 ? -1 : 0;
	}

	char *text = ocre_util_path("The container can change %s'%.*s', because it is also %s '%.*s', which is not "
				    "read-only",
				    part ? "a part of " : "", (int)(find_delimiter(device, '=') - device), device,
				    same || part ? "mounted at" : "inside of",
				    (int)(find_delimiter(other, '=') - other), other);

	const int rc = text ? ocre_util_string_array_append(warnings, text) : -1;

	free(text);

	return rc;
}

/* The container cannot change anything in a read-only mount, but it can still reach the same files in another one */
static int check_read_only(char *const *devices, char ***warnings, struct ocre_error *error)
{
	int rc = 0;

	for (char *const *device = devices; *device && !rc; device++) {
		bool read_only = false;
		char *source = get_real_source(*device, &read_only);

		rc = source || !errno ? 0 : -1;

		for (char *const *other = devices; source && read_only && *other && !rc; other++) {
			bool other_read_only = false;
			char *directory = get_real_source(*other, &other_read_only);

			rc = directory || !errno ? 0 : -1;

			if (directory && !other_read_only) {
				rc = compare_read_only(*device, source, *other, directory, warnings);
			}

			free(directory);
		}

		free(source);
	}

	if (rc) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return rc;
}

/* Get the directory or the file of a mount, to be freed. For a volume, it is its directory, which is created later. */
static char *get_source(const char *workdir, const char *mount, bool *is_volume, struct ocre_error *error)
{
	const int len = strcspn(mount, ":");

	*is_volume = mount[0] != '/';

	/* The working directory exists, so it can be made absolute. This is needed if it is relative. */

	char *absolute = *is_volume ? ocre_platform_absolute_path(workdir) : NULL;
	char *source = absolute	    ? ocre_util_path("%s/" OCRE_VOLUMES_DIR "/%.*s", absolute, len, mount)
		       : *is_volume ? NULL
				    : strndup(mount, len);

	free(absolute);

	if (!source) {
		LOG_ERR("Failed to get the path of '%s'", mount);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return source;
}

/* Make the list of everything that the container can access: its root directory, which can be NULL, the mounts, and its
 * devices. For the runtime engine, all of them are devices.
 */
static char **make_devices(const char *rootfs, const char *workdir, char *const *mounts, char *const *devices,
			   bool saved, struct ocre_error *error)
{
	/* The sizes count the NULL at the end too, but they are 0 if there is no array */

	const size_t size = ocre_util_string_array_size((const char **)mounts) +
			    ocre_util_string_array_size((const char **)devices) + 2;

	char **all = calloc(size, sizeof(char *));
	if (!all) {
		LOG_ERR("Failed to allocate memory for the devices");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	/* The source of a saved container could be there later, for example a memory card */

	if (rootfs && add_bind(all, "/", 1, rootfs, false, saved, error)) {
		goto error;
	}

	for (; mounts && *mounts; mounts++) {
		bool is_volume;
		const char *path = strchr(*mounts, ':') + 1;
		const size_t len = strcspn(path, ":");
		char *source = get_source(workdir, *mounts, &is_volume, error);

		const int rc = source ? add_bind(all, path, len, source, path[len], saved || is_volume, error) : -1;

		free(source);

		if (rc) {
			goto error;
		}
	}

	for (; devices && *devices; devices++) {
		if (add_device(all, *devices, saved, error)) {
			goto error;
		}
	}

	return all;

error:
	ocre_util_string_array_free(all);

	return NULL;
}

#ifdef CONFIG_OCRE_VFS
/* Tell if the image says that its program writes in this directory */
static bool is_image_volume(const struct ocre_container_image *image, const char *path)
{
	return ocre_util_string_array_lookup((const char **)image->info.volumes, path);
}
#endif

/* Tell if the image has a directory at this path. Returns 1 if it is empty, 2 if not, and negative if there is not
 * enough memory. */
static int has_directory(const struct ocre_container_image *image, const char *path)
{
	const struct ocre_oci_files *files = ocre_container_files_get_table(image->files);

	if (!files || !strcmp(path, "/")) {
		return 0;
	}

	const struct ocre_oci_file *file = ocre_oci_files_find(files, path);

	if (!file) {
		return errno == ENOENT ? 0 : -1;
	}

	/* Not with the path of the user, which can have a link */

	return file->type != OCRE_OCI_DIRECTORY ? 0 : ocre_oci_files_get_child(files, file->path, 0) ? 2 : 1;
}

/* Create the volume of a mount. Only a new container brings its files. Later, it could have removed them on purpose.
 * Returns 1 if the volume is new. */
static int create_volume(const char *workdir, const char *mount, const struct ocre_container_image *image,
			 bool is_new_container, const char *container_id, struct ocre_error *error)
{
	char *name = strdup(mount);

	if (!name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	char *path = strchr(name, ':');

	*path++ = '\0';

	const size_t len = strcspn(path, ":");
	const bool read_only = path[len];

	path[len] = '\0';

	/* Without a copy, the container reads the files directly from the image. Check use_image_files(). */

	const int copies = is_new_container && !read_only && !normalize(path) ? has_directory(image, path) : 0;
	const int rc =
		copies < 0 ? -1
			   : ocre_volume_create(workdir, name, copies ? image->files : NULL, path, container_id, error);

	free(name);

	return rc;
}

/* Create the volumes of the mounts that do not exist yet. They stay, also if the container cannot be created after
 * this: another container could already use them.
 */
static int create_volumes(const char *workdir, char *const *mounts, const struct ocre_container_image *image,
			  bool is_new_container, const char *container_id, struct ocre_error *error)
{
	for (; mounts && *mounts; mounts++) {
		if (**mounts != '/' &&
		    create_volume(workdir, *mounts, image, is_new_container, container_id, error) < 0) {
			/* Everything else has already set the reason */

			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			return -1;
		}
	}

	return 0;
}

void ocre_container_additions_clear(struct ocre_container_additions *additions)
{
	ocre_util_string_array_free(additions->devices);
	ocre_util_string_array_free(additions->warnings);
	memset(additions, 0, sizeof(*additions));
}

/* Compare the settings of a new container with what the image needs, and add to the list what nobody has to allow */
static int check_needs(const struct ocre_container_image *image, const struct ocre_container_config *config,
		       char *const *environment, char ***devices, struct ocre_oci_requirements *requirements,
		       struct ocre_error *error)
{
	const struct ocre_oci_given given = {
		.image = config->image,
		.devices = (const char *const *)*devices,
		.capabilities = (const char *const *)config->capabilities,
		.environment = (const char *const *)environment,
		.no_needs = (const char *const *)config->no_needs,
		.volumes = (const char *const *)image->info.volumes,
#ifdef CONFIG_OCRE_VFS
		.files = ocre_container_files_get_table(image->files),
#endif
		.program_size = image->info.program_size,
	};

	if (ocre_oci_requirements_check((const char *const *)image->info.needs, &given, requirements, error)) {
		return -1;
	}

	for (char *const *device = requirements->devices; device && *device; device++) {
		if (append_device(devices, *device, false, error)) {
			return -1;
		}
	}

	return 0;
}

/* Tell if a device has this path, or one above it. The root directory of the container is not meant. */
static bool is_covered(char *const *devices, const char *path, bool above)
{
	for (; *devices; devices++) {
		const char *device = *devices;
		const char *rest = path;
		bool same = strncmp(device, "/=", strlen("/=")) != 0;

		while (same && *device && *device != '=') {
			device += device[0] == '\\' && device[1] ? 1 : 0;
			same = *device++ == *rest++;
		}

		if (same && (!*rest || (above && *rest == '/'))) {
			return true;
		}
	}

	return false;
}

/* A volume inside of another one is a part of it */
static bool is_inner_volume(char *const *volumes, const char *path)
{
	for (; *volumes; volumes++) {
		const size_t len = strlen(*volumes);

		if (len > 1 && !strncmp(*volumes, path, len) && path[len] == '/') {
			return true;
		}
	}

	return false;
}

/* Tell if the container has its own copy of a volume, in its root directory */
static bool is_own_volume(const struct ocre_container_image *image, char *const *devices, const char *path)
{
	return strcmp(path, "/") && !is_inner_volume(image->info.volumes, path) && !is_covered(devices, path, true);
}

/* Where the container's own copy of a volume is. If it has to be mounted, this is not in the root directory: the
 * program could put a link to any directory of the host there, and the next start would mount that one.
 */
static char *get_own_volume(const char *rootfs, const char *path, bool is_mounted)
{
	const int parent = (int)(strrchr(rootfs, '/') - rootfs);

	return is_mounted ? ocre_util_path("%.*s/volumes%s", parent, rootfs, path)
			  : ocre_util_path("%s%s", rootfs, path);
}

/* Create the directory of an own volume, with everything above it. What is above the root directory exists. */
static int create_own_volume(const char *rootfs, char *target, struct ocre_error *error)
{
	for (char *slash = target + (strrchr(rootfs, '/') - rootfs) + 1; slash; slash++) {
		slash = strchr(slash, '/');

		if (slash) {
			*slash = '\0';
		}

		const int rc = ocre_util_create_directory(target, error);

		if (!slash) {
			return rc;
		}

		*slash = '/';

		if (rc) {
			break;
		}
	}

	return -1;
}

/* Tell if a device of the image hides this path of the root directory. Returns negative if there is no memory. */
static int is_below_image(const struct ocre_container_image *image, const char *path)
{
	const char *name;
	const struct ocre_oci_files *files = ocre_container_files_get_table(image->files);
	const size_t len = strcspn(path + 1, "/");

	if (!files || !path[len + 1]) {
		return 0;
	}

	for (unsigned int i = 0; (name = ocre_oci_files_get_child(files, "", i)); i++) {
		if (!strncmp(name, path + 1, len) && !name[len]) {
			return ocre_oci_files_find(files, name) ? 1 : errno == ENOENT ? 0 : -1;
		}
	}

	return 0;
}

/* The volumes that the user has not given. The files of the image are above some of them, so these are mounted again.
 */
static int add_own_volumes(const char *rootfs, const struct ocre_container_image *image, char *const *given,
			   bool is_new, char ***devices, struct ocre_error *error)
{
	for (char *const *volume = image->info.volumes; volume && *volume; volume++) {
		if (!is_own_volume(image, given, *volume)) {
			continue;
		}

		const int below = is_below_image(image, *volume);
		char *target = below < 0 ? NULL : get_own_volume(rootfs, *volume, below);
		int rc = target ? 0 : -1;

		if (target && is_new) {
			rc = create_own_volume(rootfs, target, error) ||
			     ocre_container_files_copy(image->files, *volume, target, error);
		}

		if (!rc && below) {
			char *larger[2] = {NULL, NULL};

			rc = add_bind(larger, *volume, strlen(*volume), target, false, !is_new, error) ||
			     append_device(devices, larger[0], !is_new, error);
			free(larger[0]);
		}

		free(target);

		if (rc) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			return -1;
		}
	}

	return 0;
}

#ifdef CONFIG_OCRE_VFS

/* The driver reads them from the layers. Each entry at the top of the image is one device. */
static int add_image_files(const char *rootfs, const struct ocre_container_image *image, char *const *given,
			   char ***devices, struct ocre_error *error)
{
	const char *name;
	const struct ocre_oci_files *files = ocre_container_files_get_table(image->files);

	for (unsigned int i = 0; files && (name = ocre_oci_files_get_child(files, "", i)); i++) {
		char *path = ocre_util_path("/%s", name);
		char *device = path ? malloc(4 * strlen(name) + sizeof("/=" OCRE_VFS_IMAGE_DRIVER ",src=")) : NULL;
		int rc = -1;

		if (!device) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		} else if (is_covered(given, path, false) || (rootfs && is_image_volume(image, path))) {
			/* The user has something else there, or the container has a copy */

			rc = 0;
		} else if (!ocre_oci_files_find(files, name)) {
			/* A link to nothing */

			rc = errno == ENOENT ? 0 : -1;

			if (rc) {
				ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			}
		} else {
			char *end = put_escaped(device, path, strlen(path));

			end += sprintf(end, "=" OCRE_VFS_IMAGE_DRIVER ",src=");
			put_escaped(end, name, strlen(name));
			rc = append_device(devices, device, false, error);
		}

		free(device);
		free(path);

		if (rc) {
			return -1;
		}
	}

	return 0;
}

#endif

#ifdef CONFIG_OCRE_VFS

/* A volume that is still empty shows the files that the image has at its place. They are only copied for a container
 * that can change them. For the others, the directory of the image takes the place of the volume, until the container
 * is loaded again. If the image has no files there, the container gets the volume, to see what others write into it.
 */
static int use_image_files(const char *workdir, char *const *mounts, const struct ocre_container_image *image,
			   char **devices, struct ocre_error *error)
{
	for (; mounts && *mounts; mounts++) {
		char *name = (*mounts)[0] == '/' ? NULL : strdup(*mounts);
		char *path = name ? strchr(name, ':') : NULL;
		char *mode = path ? strchr(path + 1, ':') : NULL;
		int rc = (*mounts)[0] == '/' || name ? 0 : -1;

		if (mode) {
			*path++ = '\0';
			*mode = '\0';
		}

		const int found = mode && !normalize(path) ? has_directory(image, path) : 0;

		rc = found < 0 ? -1 : rc;

		if (found > 1 && ocre_volume_is_empty(workdir, name)) {
			for (char **device = devices; *device && !rc; device++) {
				if (!is_covered((char *[]){*device, NULL}, path, false)) {
					continue;
				}

				char *new = malloc(4 * strlen(path) + sizeof("=" OCRE_VFS_IMAGE_DRIVER ",src="));

				if (!new) {
					rc = -1;
					break;
				}

				char *end = put_escaped(new, path, strlen(path));

				end += sprintf(end, "=" OCRE_VFS_IMAGE_DRIVER ",src=");
				put_escaped(end, path + 1, strlen(path + 1));
				free(*device);
				*device = new;
			}
		}

		free(name);

		if (rc) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			return -1;
		}
	}

	return 0;
}

#endif

/* Add everything that the container gets from the image. This does not change what the user has given. */
static int add_files(const char *rootfs, const struct ocre_container_image *image, bool is_new, char ***devices,
		     char ***warnings, struct ocre_error *error)
{
	char **given = ocre_util_string_array_deep_dup((const char **)*devices);

	(void)warnings;

	if (!given) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	int rc = rootfs ? add_own_volumes(rootfs, image, given, is_new, devices, error) : 0;

#ifdef CONFIG_OCRE_VFS
	rc = rc || add_image_files(rootfs, image, given, devices, error);
#else
	if (image->files && ocre_util_string_array_append(warnings, "The container cannot read the files of the image, "
								    "because this Ocre has no virtual files")) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		rc = -1;
	}
#endif

	ocre_util_string_array_free(given);

	return rc ? -1 : 0;
}

#ifdef CONFIG_OCRE_VFS
/* For check_files() */
struct file_check {
	struct ocre_oci_requirements *requirements;
	struct ocre_error *error;
};

/* The runtime engine calls this when the drivers know what they serve */
static int check_files(void *arg, struct ocre_vfs *vfs)
{
	bool failed = false;
	const struct file_check *check = arg;

	for (size_t i = 0; i < check->requirements->count; i++) {
		struct ocre_error problem = {0};
		const struct ocre_oci_need *need = &check->requirements->needs[i];
		const struct ocre_vfs_need file = {
			.name = need->name,
			.path = need->subject,
			.protocol = need->protocol,
			.words = (const char *const *)need->words,
		};

		if (need->kind != OCRE_OCI_NEED_MOUNT || !need->known) {
			continue;
		}

		const int rc = ocre_vfs_check(vfs, &file, &problem);

		if (rc < 0 && !failed) {
			ocre_error_set(check->error, OCRE_ERROR_FAILED, "%s", problem.text);
			failed = true;
		} else if (rc < 0) {
			ocre_error_add_line(check->error, "%s", problem.text);
		} else if (rc == OCRE_VFS_UNKNOWN &&
			   ocre_util_string_array_append(&check->requirements->warnings, problem.text)) {
			ocre_error_set(check->error, OCRE_ERROR_FAILED, "Not enough memory");
			failed = true;
		}

		ocre_error_clear(&problem);
	}

	return failed ? -1 : 0;
}

static bool has_files(const struct ocre_oci_requirements *requirements)
{
	for (size_t i = 0; i < requirements->count; i++) {
		if (requirements->needs[i].kind == OCRE_OCI_NEED_MOUNT) {
			return true;
		}
	}

	return false;
}
#endif

struct ocre_container *ocre_container_create(const char *rootfs, const char *context_workdir, const char *directory,
					     void *shared_heap, size_t shared_heap_size, const char *container_id,
					     const struct ocre_container_config *config, const int stdio[3], bool saved,
					     bool usable, struct ocre_container_additions *additions,
					     struct ocre_error *error)
{
	static const struct ocre_container_config none = {0};
	static const int no_stdio[3] = {0};
	int rc;
	char **devices = NULL;
	struct ocre_container_image image = {0};
	struct ocre_oci_requirements requirements = {0};

	const bool detached = config->detached;
	const char *image_name = config->image;

	if (additions) {
		*additions = (struct ocre_container_additions){0};
	}

	if (!usable) {
		config = &none;
		stdio = no_stdio;
	}

	int stdin_fd = stdio[0];
	int stdout_fd = stdio[1];
	int stderr_fd = stdio[2];

	for (char *const *mount = config->mounts; mount && *mount; mount++) {
		if (check_mount(*mount, error)) {
			return NULL;
		}
	}

	for (char *const *device = config->devices; device && *device; device++) {
		const char *problem = ocre_check_device(*device);
		if (problem) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid device format: '%s': %s", *device, problem);
			return NULL;
		}

		if (is_image_device(*device)) {
			ocre_error_set(
				error, OCRE_ERROR_FAILED,
				"The driver 'image' cannot be chosen, because Ocre uses it for the files of the image");
			return NULL;
		}
	}

	struct ocre_container *container = malloc(sizeof(struct ocre_container));

	if (!container) {
		LOG_ERR("Failed to allocate memory: errno=%d", errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	memset(container, 0, sizeof(struct ocre_container));

	for (int i = 0; i < 2; i++) {
		container->logged[i] = (struct logged_stream){.container = container, .number = i + 1, .fd = -1};
		container->foreground[i] = i + 1;
	}

	for (int i = 0; i < 3; i++) {
		container->files[i] = -1;
	}

	container->input = -1;
	container->run_input = -1;
	container->stdin_fd = -1;
	container->empty_input = -1;
	container->own_input = -1;
	container->typed_input = -1;
	container->references = 1;
	container->detached = detached;

	/* The context has already checked the policy */

	ocre_restart_parse(config->restart, &container->restart);

	container->image = strdup(image_name);
	if (!container->image) {
		LOG_ERR("Failed to allocate memory for image: errno=%d", errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error_free;
	}

	container->id = strdup(container_id);
	if (!container->id) {
		LOG_ERR("Failed to allocate memory for id: errno=%d", errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error_free;
	}

	if (usable && ocre_container_image_open(context_workdir, config, &image, error)) {
		goto error_free;
	}

	/* The container keeps these two */

	container->argv = image.arguments;
	container->envp = image.environment;
	image.arguments = NULL;
	image.environment = NULL;

	const char *runtime = config->runtime ? config->runtime : image.info.runtime;

	if (usable && !runtime) {
		container->runtime = ocre_choose_runtime(image.info.platform, image.info.aot, error);
		if (!container->runtime) {
			goto error_free;
		}
	} else if (usable && !(container->runtime = ocre_get_runtime(runtime))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no runtime engine '%s'", runtime);
		goto error_free;
	}

	rc = pthread_mutex_init(&container->mutex, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize mutex: rc=%d", rc);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the container: %s", strerror(rc));
		goto error_free;
	}

	rc = init_condition(&container->cond_stop);
	if (rc) {
		LOG_ERR("Failed to initialize stop conditional variable: rc=%d", rc);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the container: %s", strerror(rc));
		goto error_mutex;
	}

	rc = sem_init(&container->sem_start, 0, 0);
	if (rc) {
		const int saved_errno = errno;

		LOG_ERR("Failed to initialize start semaphore: rc=%d, errno=%d", rc, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the container: %s",
			       strerror(saved_errno));
		goto error_cond;
	}

	if (!usable) {
		container->status = OCRE_CONTAINER_STATUS_ERROR;
		return container;
	}

	if (stdin_fd > 0) {
		container->stdin_fd = stdin_fd;
	} else if (!container->detached) {
		container->stdin_fd = open_own_input(container);
	} else if (config->interactive && CAN_ATTACH) {
		container->interactive = true;
	} else {
		container->stdin_fd = open_empty_input(container);
	}
	if (stdout_fd <= 0) {
		stdout_fd = open_logged_stream(&container->logged[0]);
	}
	if (stderr_fd <= 0) {
		stderr_fd = open_logged_stream(&container->logged[1]);
	}
	if ((container->stdin_fd < 0 && !container->interactive) || stdout_fd < 0 || stderr_fd < 0) {
		/* The details are in the log */

		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open the input or the output of the container");
		goto error_sem;
	}

	devices = make_devices(rootfs, context_workdir, config->mounts, config->devices, saved, error);
	if (!devices || (additions && check_needs(&image, config, container->envp, &devices, &requirements, error)) ||
	    add_files(rootfs, &image, additions, &devices, &requirements.warnings, error)) {
		goto error_sem;
	}

	/* When everything else is fine, so a mistake in the settings does not leave volumes behind */

	if (create_volumes(context_workdir, config->mounts, &image, additions, container_id, error)) {
		goto error_sem;
	}

#ifdef CONFIG_OCRE_VFS
	/* Another mount of the same volume can have filled it now */

	if (use_image_files(context_workdir, config->mounts, &image, devices, error)) {
		goto error_sem;
	}
#endif

	/* Now the directories of the volumes exist too */

	if (additions && check_read_only(devices, &requirements.warnings, error)) {
		goto error_sem;
	}

#ifdef CONFIG_OCRE_VFS
	struct file_check file_check = {.requirements = &requirements, .error = error};
#endif

	const struct ocre_runtime_create_args args = {
		.container_id = container_id,
		.img_path = image.path,
		.img_offset = image.info.program_offset,
		.img_size = image.info.program_size,
		.program = container->argv[0],
		.image = container->image,
		.context_workdir = context_workdir,
		.capabilities = (const char **)config->capabilities,
		.argv = (const char **)container->argv + 1,
		.envp = (const char **)container->envp,
		.devices = (const char **)devices,
#ifdef CONFIG_OCRE_VFS
		.image_files = ocre_container_files_get_image(image.files),
		.check_files = has_files(&requirements) ? check_files : NULL,
		.check_files_arg = &file_check,
#endif
		.shared_heap = shared_heap,
		.shared_heap_size = shared_heap_size,
		.stdout_fd = stdout_fd,
		.stderr_fd = stderr_fd,
		.error = error,
	};

	container->runtime_context = container->runtime->create(&args);

	if (!container->runtime_context) {
		/* Only if the runtime engine did not tell why */

		ocre_error_set(error, OCRE_ERROR_FAILED, "The runtime engine '%s' failed to create the container",
			       container->runtime->runtime_name);
		goto error_sem;
	}

	/* The runtime engine uses them until the end */

	container->image_files = image.files;
	image.files = NULL;

	if (additions) {
		additions->devices = requirements.devices;
		additions->warnings = requirements.warnings;
		requirements.devices = NULL;
		requirements.warnings = NULL;
	}

	/* Where it is saved, to remember there if it has to start after a reset. This is only written if the user
	 * starts or stops it. After an error, it is not known, and the next start or stop writes it again.
	 */

	container->directory = directory;
	container->starts_at_boot = directory ? ocre_container_store_get_restart(directory) : 0;

	container->status = OCRE_CONTAINER_STATUS_CREATED;

	LOG_INF("Created container '%s' with runtime engine '%s' (path '%s')", container->id,
		usable ? container->runtime->runtime_name : "none", image.path);

	ocre_util_string_array_free(devices);
	ocre_oci_requirements_clear(&requirements);
	ocre_container_image_clear(&image);

	return container;

error_sem:
	rc = sem_destroy(&container->sem_start);
	if (rc) {
		LOG_ERR("Failed to deinitialize start semaphore: rc=%d", rc);
	}

error_cond:
	rc = pthread_cond_destroy(&container->cond_stop);
	if (rc) {
		LOG_ERR("Failed to deinitialize stop conditional variable: rc=%d", rc);
	}

error_mutex:
	rc = pthread_mutex_destroy(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to deinitialize mutex: rc=%d", rc);
	}

error_free:
	close_input(container);
	close_log(container);
	ocre_util_string_array_free(container->argv);
	ocre_util_string_array_free(container->envp);

	ocre_util_string_array_free(devices);
	ocre_oci_requirements_clear(&requirements);
	ocre_container_image_clear(&image);

	free(container->image);
	free(container->id);
	free(container);

	return NULL;
}

int ocre_container_destroy(struct ocre_container *container, struct ocre_error *error)
{
	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	lock(container);

	cancel_restart_locked(container);

	ocre_container_status_t status = ocre_container_status_locked(container);
	if (status != OCRE_CONTAINER_STATUS_EXITED && status != OCRE_CONTAINER_STATUS_STOPPED &&
	    status != OCRE_CONTAINER_STATUS_CREATED && status != OCRE_CONTAINER_STATUS_ERROR &&
	    !(container->removing && pthread_equal(container->thread, pthread_self()))) {
		ocre_error_set(error, OCRE_ERROR_IN_USE, "Container '%s' is %s", container->id,
			       status == OCRE_CONTAINER_STATUS_PAUSED ? "paused" : "running");
		unlock(container);
		return -1;
	}

	/* From now on, nobody can use it. It has already exited, but there can be other threads that are just about to
	 * know it, or that still read its log. Do not wait for them, because the context is locked: who reads can be
	 * blocked for as long as the user wants.
	 */

	container->status = OCRE_CONTAINER_STATUS_UNKNOWN;

	/* The context frees it. A stop or a kill that has waited until now must not write there. */

	container->directory = NULL;
	container->context = NULL;

	if (container->runtime) {
		container->runtime->destroy(container->runtime_context);
	}

	ocre_container_files_close(container->image_files);
	close_input(container);

	ocre_util_string_array_free(container->argv);
	ocre_util_string_array_free(container->envp);

	LOG_INF("Removed container '%s'", container->id);

	release_locked(container);

	return 0;
}

void ocre_container_hold(struct ocre_container *container)
{
	lock(container);
	container->references++;
	unlock(container);
}

void ocre_container_release(struct ocre_container *container)
{
	if (!container) {
		return;
	}

	lock(container);
	release_locked(container);
}

void ocre_container_set_context(struct ocre_container *container, struct ocre_context *context, bool auto_remove)
{
	container->context = context;
	container->auto_remove = auto_remove;
}

void ocre_container_join_ended_thread(struct ocre_container *container)
{
	if (pthread_mutex_trylock(&container->mutex)) {
		return;
	}

	ocre_container_status_locked(container);
	unlock(container);
}

static int create_thread(struct ocre_container *container)
{
#ifdef CONFIG_OCRE_CONTAINER_STACK_SIZE
	pthread_attr_t attr;

	int rc = pthread_attr_init(&attr);
	if (rc) {
		return rc;
	}

	rc = pthread_attr_setstacksize(&attr, CONFIG_OCRE_CONTAINER_STACK_SIZE);

	/* It lowers its priority itself while the container runs. Check container_thread(). */

	if (!rc) {
		rc = pthread_attr_setinheritsched(&attr, PTHREAD_INHERIT_SCHED);
	}

	if (!rc) {
		rc = pthread_create(&container->thread, &attr, container_thread, container);
	}

	pthread_attr_destroy(&attr);

	return rc;
#else
	/* In Zephyr, the stack belongs to the attributes. Without them, it is freed together with the thread. */

	return pthread_create(&container->thread, NULL, container_thread, container);
#endif
}

/* Who types something for a container */
struct attached {
	struct ocre_container *container;
	const struct waiter *waiter; /* Only for its run. NULL for a user who stays when the container starts again. */
	int stdin_fd;
	int stdout_fd;
	bool raw; /* The input is not a terminal, so there are no keys and no lines */
	struct ocre_detach_keys keys;
	struct ocre_line line;
	size_t sent; /* How much of a complete line the container has already got */
	bool complete;
	bool end;	      /* There is nothing after this line */
	bool active;	      /* There was something to read the last time, so there is probably more */
	int64_t start_time;   /* When the program of the container has started, if it reads what we type */
	int64_t held_since;   /* Since when a complete line waits. 0 if none does. */
	char echo[ECHO_SIZE]; /* What the user did not see yet */
	size_t echo_len;
};

/* Only for something that does not block. Otherwise, it only means that there was nothing to read. */
static bool is_gone(ssize_t len)
{
	return len < 0 && errno != EAGAIN && errno != EINTR;
}

/* The caller does not want to wait anymore. It does not matter what can be read. */
static bool is_cancelled(int cancel_fd)
{
	char data[16];

	if (cancel_fd < 0) {
		return false;
	}

	const ssize_t len = read(cancel_fd, data, sizeof(data));

	return len >= 0 || is_gone(len);
}

#ifdef CAN_TYPE_INPUT
static bool send_typed(struct attached *attached);
static void show_echo(struct attached *attached);
#endif

/* Wait for the end of the container, or for the next time to look if this is cancelled. Returns 1 if it is cancelled.
 * If the container reads what somebody types, attached is about them, until there is no more. Otherwise it is NULL.
 *
 * Nothing can wait for a condition and for a file descriptor at the same time. On Zephyr, not even poll() can wait for
 * a key of the shell.
 */
static int wait_or_cancel_locked(struct ocre_container *container, const struct waiter *waiter, int cancel_fd,
				 struct attached **attached, int64_t *interval_ms)
{
	if (cancel_fd < 0 && !*attached) {
		const int rc = pthread_cond_wait(&container->cond_stop, &container->mutex);

		if (rc) {
			LOG_ERR("Failed to wait on stop conditional variable: rc=%d", rc);
		}

		return rc ? -1 : 0;
	}

	/* Reading can call a function of the caller, which could use the container */

	unlock(container);
	const bool cancelled = is_cancelled(cancel_fd);
#ifdef CAN_TYPE_INPUT

	if (*attached) {
		(*attached)->waiter = waiter;

		const bool more = !cancelled && send_typed(*attached);

		show_echo(*attached);
		(*attached)->waiter = NULL;
		*attached = more ? *attached : NULL;
	}
#endif
	lock(container);

	if (waiter->exited || cancelled) {
		return waiter->exited ? 0 : 1;
	}

	const int64_t typing_ms = *attached && (*attached)->active ? PASTE_INTERVAL_MS : ATTACH_INTERVAL_US / 1000;
	const int rc = wait_until_locked(container, ocre_now_ms() + (*attached ? typing_ms : *interval_ms));

	if (rc == ETIMEDOUT && *attached) {
		return 0;
	}

	if (rc == ETIMEDOUT) {
		*interval_ms = 2 * *interval_ms < LAST_CANCEL_INTERVAL_MS ? 2 * *interval_ms : LAST_CANCEL_INTERVAL_MS;
		return 0;
	}

	return rc ? -1 : 0;
}

/* The error of a container that does not have the right status for something. problem follows its name. */
static void set_status_error(struct ocre_error *error, const struct ocre_container *container,
			     enum ocre_error_code code, const char *problem)
{
	if (container->status == OCRE_CONTAINER_STATUS_UNKNOWN) {
		code = OCRE_ERROR_NOT_FOUND;
		problem = "does not exist";
	} else if (container->status == OCRE_CONTAINER_STATUS_ERROR) {
		code = OCRE_ERROR_FAILED;
		problem = "cannot be used. It can only be removed";
	}

	ocre_error_set(error, code, "Container '%s' %s", container->id, problem);
}

/* If the container has only a part of our line, the rest is lost, and nobody has to wait for it anymore */
static void leave_input_locked(const struct attached *attached)
{
	struct ocre_container *container = attached->container;

	if (container->input_user == attached) {
		container->input_user = NULL;
	}
}

/* The container can be removed while this waits, so the caller has to hold it. Returns 1 if it was cancelled. */
static int wait_locked(struct ocre_container *container, int *status, int cancel_fd, struct attached *attached,
		       struct ocre_error *error)
{
	if (container->status == OCRE_CONTAINER_STATUS_UNKNOWN || container->status == OCRE_CONTAINER_STATUS_CREATED ||
	    container->status == OCRE_CONTAINER_STATUS_ERROR) {
		set_status_error(error, container, OCRE_ERROR_NOT_RUNNING, "has not started");
		return -1;
	}

	/* If it exits, somebody else could start it again before we get the mutex. So, the status is not enough. */

	struct waiter waiter = {.exit_code = container->exit_code, .exited = true};

	if (container->status == OCRE_CONTAINER_STATUS_RUNNING || container->status == OCRE_CONTAINER_STATUS_PAUSED) {
		waiter.exited = false;

		/* cppcheck-suppress autoVariables ; it is not in the list anymore when this function returns */
		LL_PREPEND(container->waiting, &waiter);
	}

	int64_t interval_ms = CANCEL_INTERVAL_MS;

	LOG_INF("Waiting for container '%s'", container->id);

	while (!waiter.exited) {
		const int rc = wait_or_cancel_locked(container, &waiter, cancel_fd, &attached, &interval_ms);
		if (rc) {
			LL_DELETE(container->waiting, &waiter);

			if (rc < 0) {
				ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to wait for container '%s'",
					       container->id);
			}

			return rc;
		}
	}

	if (container->thread_ended && ocre_container_status_locked(container) == OCRE_CONTAINER_STATUS_UNKNOWN) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to wait for container '%s'", container->id);
		return -1;
	}

	LOG_INF("Container '%s' has ended", container->id);
	if (status) {
		*status = waiter.exit_code;
	}

	return 0;
}

/* The container gets its own copies of the files */
static int set_files_locked(struct ocre_container *container, const int stdio[3], struct ocre_error *error)
{
#ifdef CONFIG_OCRE_CONTAINER_INPUT
	for (int i = 0; i < 3; i++) {
		if (stdio[i] < 0) {
			continue;
		}

		container->files[i] = fcntl(stdio[i], F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
		if (container->files[i] < 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to use the files of the client: %s",
				       strerror(errno));
			close_files_locked(container);
			return -1;
		}
	}

	return 0;
#else
	(void)container;
	(void)stdio;

	ocre_error_set(error, OCRE_ERROR_FAILED, "On this system, a container cannot use the files of the client");

	return -1;
#endif
}

static int set_input_locked(struct ocre_container *container, int stdin_fd)
{
	if (container->status == OCRE_CONTAINER_STATUS_UNKNOWN) {
		LOG_DBG("Container '%s' was removed", container->id);
#ifdef CAN_TYPE_INPUT
	} else if (!container->detached && container->stdin_fd == STDIN_FILENO) {
		container->typed_input = stdin_fd;
		return 0;
#endif
	} else if (container->own_input < 0) {
		LOG_ERR("The input of container '%s' cannot be changed", container->id);
#ifdef CONFIG_OCRE_CONTAINER_INPUT
	} else {
		return change_own_input(container, stdin_fd);
#endif
	}

	return -1;
}

/* not_started tells that the container could be started later. Otherwise it runs, or is already removed. */
static int start_container(struct ocre_container *container, const struct ocre_container_files *files,
			   bool *not_started, int *exit_status, int cancel_fd, struct ocre_error *error)
{
	int ret = -1;

	lock(container);

	cancel_restart_locked(container);

	ocre_container_status_t status = ocre_container_status_locked(container);
	if (status != OCRE_CONTAINER_STATUS_CREATED && status != OCRE_CONTAINER_STATUS_EXITED &&
	    status != OCRE_CONTAINER_STATUS_STOPPED) {
		set_status_error(error, container, OCRE_ERROR_IN_USE,
				 status == OCRE_CONTAINER_STATUS_PAUSED ? "is paused" : "is already running");
		goto finish;
	}

	if (files && files->at_boot && status != OCRE_CONTAINER_STATUS_CREATED) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The user has already used container '%s'", container->id);
		goto finish;
	}

	*not_started = true;

	/* Only now. If somebody else has started it, that run keeps its files. */

	/* cppcheck-suppress knownConditionTrueFalse ; it always fails on a system that cannot copy file descriptors */
	if (files && files->own && set_files_locked(container, files->own, error)) {
		goto finish;
	}

	if (files && files->foreground) {
		set_foreground_locked(container, files->foreground[0], files->foreground[1]);
	}

	if (files && files->input) {
		set_input_locked(container, *files->input);
		container->input_owner = files;
	}

	if (files && files->reserved) {
		files->reserved(files->arg);
	}

	/* Before it runs, because it could reset the device */

	const int started_at_boot = container->starts_at_boot;

	if (set_start_at_boot_locked(container, ocre_restart_at_boot(&container->restart, true, false), error)) {
		close_files_locked(container);
		goto finish;
	}

	container->stopped = false;
	container->restart.retries = 0;
	container->restart.delay_ms = 0;
	set_running_locked(container);

	start_log(container);

	int rc = create_thread(container);
	if (rc) {
		LOG_ERR("Failed to create thread: rc=%d", rc);
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Failed to create the thread of the container, probably there is not enough memory: %s",
			       strerror(rc));

		/* It can work the next time, for example when another container has ended and there is memory again */

		container->starting = false;
		container->status = status;
		set_foreground_locked(container, -1, -1);
		close_input_locked(container);
		close_files_locked(container);

		if (started_at_boot <= 0) {
			set_start_at_boot_locked(container, false, NULL);
		}

		goto finish;
	}

	/* The thread also uses the container */

	container->references++;
	*not_started = false;

	LOG_INF("Waiting for container '%s' to start", container->id);

	ret = wait_until_ready_locked(container);
	if (ret) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to wait for container '%s'", container->id);
	} else {
		LOG_INF("Started container '%s' on runtime '%s'", container->id, container->runtime->runtime_name);

		if (!container->detached) {
			/* This will block until the container thread exits */

			struct attached attached = {
				.container = container,
				.stdin_fd = container->typed_input,
				.stdout_fd = container->foreground[0],
				.start_time = ocre_now_ms(),
			};

			ret = wait_locked(container, exit_status, cancel_fd, container->input >= 0 ? &attached : NULL,
					  error);
			leave_input_locked(&attached);

			if (ret > 0) {
				/* It goes on, but the files belong to the caller. So now it is as for a detached one.
				 */

				/* Nobody types anything more for it, so it finds the end. Do this first: later,
				 * somebody else can have started it again, with another input.
				 */

				if (container->input >= 0) {
					close(container->input);
					container->input = -1;
				}

				leave_foreground_locked(container);
			}
		} else if (exit_status) {
			*exit_status = 0;
		}
	}

finish:
	/* The input belongs to the caller. If somebody else has started the container again, it is not ours anymore. */

	if (files && container->input_owner == files) {
		container->input_owner = NULL;
		set_input_locked(container, -1);
	}

	unlock(container);

	return ret;
}

int ocre_container_start(struct ocre_container *container, struct ocre_error *error)
{
	return ocre_container_start_and_wait(container, NULL, -1, error);
}

int ocre_container_start_and_wait(struct ocre_container *container, int *status, int cancel_fd,
				  struct ocre_error *error)
{
	return ocre_container_start_with_files(container, NULL, status, cancel_fd, error);
}

int ocre_container_start_with_files(struct ocre_container *container, const struct ocre_container_files *files,
				    int *status, int cancel_fd, struct ocre_error *error)
{
	bool not_started = false;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	/* It can remove itself before we are done with it */

	ocre_container_hold(container);

	lock(container);

	const bool auto_remove = container->auto_remove;
	struct ocre_context *context = container->context;

	unlock(container);

	/* The ones that have ended can still have their stacks, and there can be no memory for another one */

	if (context) {
		ocre_context_join_ended_threads(context);
	}

	int rc = start_container(container, files, &not_started, status, cancel_fd, error);

	/* If it runs, it removes itself when it ends. Nobody else does it for one that could not be started. After it
	 * was removed, do not use the context: it can be gone too.
	 */

	if (auto_remove && not_started && ocre_context_remove_container(context, container, NULL)) {
		LOG_ERR("Failed to automatically remove container");
		rc = -1;
	}

	ocre_container_release(container);

	return rc;
}

ocre_container_status_t ocre_container_get_status(struct ocre_container *container)
{
	if (!container) {
		LOG_ERR("Invalid arguments");
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	lock(container);

	ocre_container_status_t status = ocre_container_status_locked(container);

	unlock(container);

	return status;
}

static bool is_running_or_paused(const struct ocre_container *container)
{
	return !container->removing && (container->status == OCRE_CONTAINER_STATUS_RUNNING ||
					container->status == OCRE_CONTAINER_STATUS_PAUSED);
}

/* A paused container cannot end. To be called after asking for it, so the container does not do anything else first. */
static int continue_locked(struct ocre_container *container, struct ocre_error *error)
{
	if (container->status != OCRE_CONTAINER_STATUS_PAUSED) {
		return 0;
	}

	int rc = container->runtime->unpause(container->runtime_context);
	if (rc) {
		LOG_ERR("Failed to unpause container '%s': rc=%d", container->id, rc);
		ocre_error_set(error, OCRE_ERROR_FAILED, "The runtime engine failed to unpause container '%s'",
			       container->id);
		return -1;
	}

	container->status = OCRE_CONTAINER_STATUS_RUNNING;

	return 0;
}

/* Returns false if the container is still running after some time */
static bool wait_for_exit_locked(struct ocre_container *container)
{
	struct waiter waiter = {.exited = false};
	const int64_t deadline = ocre_now_ms() + EXIT_TIMEOUT_MS;

	/* cppcheck-suppress autoVariables ; it is not in the list anymore when this function returns */
	LL_PREPEND(container->waiting, &waiter);

	while (!waiter.exited && !wait_until_locked(container, deadline)) {
	}

	if (!waiter.exited) {
		LL_DELETE(container->waiting, &waiter);
	}

	return waiter.exited;
}

/* It has ended by itself just before this */
#define ALREADY_ENDED 1

/* The user does not want the container to run anymore. Returns 0 if it was told to end, ALREADY_ENDED, or negative. */
static int end_locked(struct ocre_container *container, int (*end)(void *runtime_context), struct ocre_error *error)
{
	wait_until_ready_locked(container);

	int rc = end(container->runtime_context);

	/* If this fails, it has just ended by itself. Then this is only for one that would start again. */

	if (!rc || container->restart.policy != RESTART_NO) {
		container->stopped = true;
	}

	if (!rc) {
		return continue_locked(container, error);
	}

	if (container->status == OCRE_CONTAINER_STATUS_RUNNING && container->restart.policy != RESTART_NO &&
	    wait_for_exit_locked(container)) {
		/* Now it does not start again */

		return ALREADY_ENDED;
	}

	ocre_error_set(error, OCRE_ERROR_NOT_RUNNING, "Container '%s' is not running", container->id);

	return -1;
}

static int end_container_locked(struct ocre_container *container, bool kill, bool by_user, struct ocre_error *error)
{
	int ret = -1;
	bool runs_again = false;

	if (cancel_restart_locked(container)) {
		/* Somebody else could have started it before this thread knew it. Then it has to stay so. */

		runs_again = is_running_or_paused(container);
		ret = 0;
	} else if (by_user && container->status == OCRE_CONTAINER_STATUS_CREATED && container->starts_at_boot > 0) {
		/* The device has just started, and this one would be next */

		container->status = OCRE_CONTAINER_STATUS_STOPPED;
		ret = 0;
	} else if (!is_running_or_paused(container)) {
		set_status_error(error, container, OCRE_ERROR_NOT_RUNNING, "is not running");
	} else if (!kill && container->stopped) {
		/* It already got the signal, and a program does not expect a second one. It could be paused since. */

		wait_until_ready_locked(container);
		ret = continue_locked(container, error);
	} else if (!kill && !container->runtime->stop) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Container '%s' does not support stop", container->id);
	} else {
		LOG_INF("Sending %s signal to container '%s'", kill ? "kill" : "stop", container->id);

		__atomic_store_n(&container->ending, true, __ATOMIC_RELAXED);
		ret = end_locked(container, kill ? container->runtime->kill : container->runtime->stop, error);
		__atomic_store_n(&container->ending, false, __ATOMIC_RELAXED);

		if (ret == ALREADY_ENDED) {
			runs_again = is_running_or_paused(container);
			ret = 0;
		}
	}

	if (!ret && by_user && !runs_again) {
		/* This also has to stay so after a reset */

		ret = set_start_at_boot_locked(container, ocre_restart_at_boot(&container->restart, true, true), error);
	}

	return ret;
}

int ocre_container_end(struct ocre_container *container, bool kill, bool by_user, struct ocre_error *error)
{
	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	lock(container);

	const int ret = end_container_locked(container, kill, by_user, error);

	unlock(container);

	return ret;
}

/* Wait until the run of this waiter has ended. When the time is over, it is killed, except if it already was. Returns 1
 * if this was cancelled.
 */
static int wait_for_end_locked(struct ocre_container *container, const struct waiter *waiter, bool killed,
			       int timeout_ms, int cancel_fd, struct ocre_error *error)
{
	int64_t interval_ms = CANCEL_INTERVAL_MS;
	int64_t deadline = ocre_now_ms() + timeout_ms;

	while (!waiter->exited) {
		/* Reading can call a function of the caller, which could use the container */

		unlock(container);
		const bool cancelled = is_cancelled(cancel_fd);
		lock(container);

		const int64_t now = ocre_now_ms();

		/* cppcheck-suppress knownConditionTrueFalse ; another thread can change it while this one has no lock
		 */
		if (waiter->exited || cancelled) {
			return waiter->exited ? 0 : 1;
		}

		if (now >= deadline && killed) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Container '%s' was killed, but it has not ended yet",
				       container->id);
			return -1;
		}

		if (now >= deadline) {
			/* If this fails, it has just ended */

			end_container_locked(container, true, true, NULL);
			killed = true;
			deadline = ocre_now_ms() + OCRE_KILL_TIMEOUT_MS;
			continue;
		}

		const int64_t next = cancel_fd < 0 || now + interval_ms > deadline ? deadline : now + interval_ms;
		const int rc = wait_until_locked(container, next);

		if (rc && rc != ETIMEDOUT) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to wait for container '%s'", container->id);
			return -1;
		}

		interval_ms = 2 * interval_ms < LAST_CANCEL_INTERVAL_MS ? 2 * interval_ms : LAST_CANCEL_INTERVAL_MS;
	}

	return 0;
}

static int end_and_wait(struct ocre_container *container, bool kill, int timeout_ms, int cancel_fd,
			struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	lock(container);

	/* It can be removed before this thread runs again */

	container->references++;

	/* Before anything else: somebody could start it again as soon as it has ended */

	struct waiter waiter = {.exited = !is_running_or_paused(container)};

	if (!waiter.exited) {
		/* cppcheck-suppress autoVariables ; it is not in the list anymore when this function returns */
		LL_PREPEND(container->waiting, &waiter);
	}

	/* A runtime engine can return any number, but here 1 means that it was cancelled */

	int ret = end_container_locked(container, kill, true, error) ? -1 : 0;

	if (!ret) {
		ret = wait_for_end_locked(container, &waiter, kill, timeout_ms, cancel_fd, error);
	}

	if (!waiter.exited) {
		LL_DELETE(container->waiting, &waiter);
	} else {
		/* This frees the stack of its thread. On a device, the next container can need the memory. */

		ocre_container_status_locked(container);
	}

	release_locked(container);

	return ret;
}

int ocre_container_stop(struct ocre_container *container, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	return ocre_container_end(container, false, true, error);
}

int ocre_container_kill(struct ocre_container *container, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	return ocre_container_end(container, true, true, error);
}

int ocre_container_stop_and_wait(struct ocre_container *container, int timeout_ms, int cancel_fd,
				 struct ocre_error *error)
{
	return end_and_wait(container, false, timeout_ms, cancel_fd, error);
}

int ocre_container_kill_and_wait(struct ocre_container *container, int cancel_fd, struct ocre_error *error)
{
	return end_and_wait(container, true, OCRE_KILL_TIMEOUT_MS, cancel_fd, error);
}

/* Pause or unpause a container that has the status from, which then gets the status to */
static int change_status(struct ocre_container *container, const char *name, int (*function)(void *runtime_context),
			 ocre_container_status_t from, ocre_container_status_t to, struct ocre_error *error)
{
	int ret = -1;

	lock(container);

	if (container->status != from || container->removing) {
		set_status_error(error, container, OCRE_ERROR_NOT_RUNNING,
				 from == OCRE_CONTAINER_STATUS_RUNNING ? "is not running" : "is not paused");
	} else if (!function) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Container '%s' does not support %s", container->id, name);
	} else {
		LOG_INF("Sending %s signal to container '%s'", name, container->id);

		wait_until_ready_locked(container);

		ret = function(container->runtime_context);
		if (ret) {
			LOG_ERR("Failed to %s container '%s': rc=%d", name, container->id, ret);
			ocre_error_set(error, OCRE_ERROR_FAILED, "The runtime engine failed to %s container '%s'", name,
				       container->id);
		} else {
			container->status = to;
		}
	}

	unlock(container);

	return ret;
}

int ocre_container_pause(struct ocre_container *container, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	return change_status(container, "pause", container->runtime ? container->runtime->pause : NULL,
			     OCRE_CONTAINER_STATUS_RUNNING, OCRE_CONTAINER_STATUS_PAUSED, error);
}

int ocre_container_unpause(struct ocre_container *container, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	return change_status(container, "unpause", container->runtime ? container->runtime->unpause : NULL,
			     OCRE_CONTAINER_STATUS_PAUSED, OCRE_CONTAINER_STATUS_RUNNING, error);
}

int ocre_container_wait(struct ocre_container *container, int *status, int cancel_fd, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	lock(container);

	/* It can be removed before this thread runs again */

	container->references++;

	int ret = wait_locked(container, status, cancel_fd, NULL, error);

	release_locked(container);

	return ret;
}

const char *ocre_container_get_runtime(const struct ocre_container *container)
{
	return container->runtime ? container->runtime->runtime_name : NULL;
}

const char *ocre_container_get_id(const struct ocre_container *container)
{
	if (!container) {
		LOG_ERR("Invalid container or id");
		return NULL;
	}

	return container->id;
}

const char *ocre_container_get_image(const struct ocre_container *container)
{
	if (!container) {
		LOG_ERR("Invalid container or id");
		return NULL;
	}

	return container->image;
}

bool ocre_container_is_detached(struct ocre_container *container)
{
	if (!container) {
		LOG_ERR("Invalid container");
		return false;
	}

	return container->detached;
}

/* Nobody reads what we write anymore. For example, "head" only wants the first lines. This is not an error. */
#define READER_IS_GONE (-2)

static int write_all(int fd, const char *data, size_t len, struct ocre_error *error)
{
	while (len) {
		ssize_t written = write(fd, data, len);
		if (written < 0 && (errno == EINTR || (errno == EAGAIN && wait_for_reader(fd, NULL, NULL)))) {
			continue;
		}

		if (written < 0 && errno == EPIPE) {
			return READER_IS_GONE;
		}

		if (written < 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to write the output of the container: %s",
				       strerror(errno));
			return -1;
		}

		data += written;
		len -= written;
	}

	return 0;
}

static bool has_reached(const struct ocre_log_position *position, const struct ocre_log_position *end)
{
	return position->record > end->record || (position->record == end->record && position->done >= end->done);
}

/* Returns negative on failure, and 1 if there is more. A container can write all the time, but there are also other
 * things to do. So if it is running, only print a part. With an end, this stops there, or a little later.
 */
static int print_log(struct ocre_log_buffer *log, struct ocre_log_position *position,
		     const struct ocre_log_position *end, bool running, int stdout_fd, int stderr_fd,
		     struct ocre_error *error)
{
	char data[128];

	for (int i = 0; !running || i < 16; i++) {
		int stream;

		if (end && has_reached(position, end)) {
			return 0;
		}

		size_t len = ocre_log_buffer_read(log, position, &stream, data, sizeof(data));
		if (!len) {
			return 0;
		}

		int rc = write_all(stream == 1 ? stdout_fd : stderr_fd, data, len, error);
		if (rc) {
			return rc;
		}
	}

	return 1;
}

/* The log stays until ocre_container_release(), also if the container is removed */
static int begin_reading(struct ocre_container *container, struct ocre_error *error)
{
	if (container->logged[0].fd < 0 && container->logged[1].fd < 0) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Container '%s' does not have logs", container->id);
		return -1;
	}

	lock(container);

	const bool exists = container->status != OCRE_CONTAINER_STATUS_UNKNOWN && !container->removing;

	if (exists) {
		container->references++;
	} else {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", container->id);
	}

	unlock(container);

	return exists ? 0 : -1;
}

/* If it is not running, and not about to start again, then everything is already in the log */
static bool get_log(struct ocre_container *container, struct ocre_log_buffer **log)
{
	lock(container);

	const bool running = is_running_or_paused(container) || (container->restarting && !container->stopped);

	*log = container->log;

	unlock(container);

	return running;
}

int ocre_container_logs(struct ocre_container *container, bool follow, int cancel_fd, int stdout_fd, int stderr_fd,
			struct ocre_error *error)
{
	int ret = 0;
	bool running;
	bool cancelled = false;
	struct ocre_log_buffer *log;
	struct ocre_log_position position = {0};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	if (begin_reading(container, error)) {
		return -1;
	}

	do {
		running = get_log(container, &log) && follow;

		/* Without follow, this is about what is in the log now. A container that writes faster than its log is
		 * printed would keep us here forever.
		 */

		const struct ocre_log_position end = !follow && log ? ocre_log_buffer_get_end(log) : position;

		ret = log ? print_log(log, &position, follow ? NULL : &end, running, stdout_fd, stderr_fd, error) : 0;

		cancelled = running && ret >= 0 && is_cancelled(cancel_fd);

		if (running && !ret && !cancelled) {
			usleep(LOG_FOLLOW_INTERVAL_US);
		}
	} while (running && ret >= 0 && !cancelled);

	ocre_container_release(container);

	if (cancelled) {
		return 1;
	}

	return ret < 0 && ret != READER_IS_GONE ? -1 : 0;
}

/* Send the line to the container. If it does not read, we try again later. */
static void send_line(struct attached *attached)
{
	bool done = true;
	struct ocre_line *line = &attached->line;
	struct ocre_container *container = attached->container;

	lock(container);

	if (container->input < 0 || (attached->waiter && attached->waiter->exited) ||
	    (attached->sent && container->input_user != attached)) {
		/* The container has no input, or somebody has ended it. Or it already belongs to the next run. */
	} else if (container->input_user && container->input_user != attached) {
		/* The line of somebody else comes first, or the container would get a mixture of both */

		done = false;
	} else if (!line->len) {
		/* The container still reads what is left, and then it finds the end */

		close(container->input);
		container->input = -1;
	} else {
		ssize_t len;

		/* This never fails because the container has closed its input: we also have the other end. It can take
		 * only a part, also if there is space for more.
		 */

		do {
			len = write(container->input, line->text + attached->sent, line->len - attached->sent);
			attached->sent += len > 0 ? len : 0;
			container->input_time = len > 0 ? ocre_now_ms() : container->input_time;
		} while (len > 0 && attached->sent < line->len);

		done = attached->sent == line->len;
		container->input_user = attached->sent && !done ? attached : NULL;
	}

	unlock(container);

	if (done) {
		attached->complete = attached->end;
		attached->end = false;
		attached->sent = 0;
		attached->held_since = 0;
		line->len = 0;
	}
}

/* A program that reads its input can need a moment for the last line. Until then, do not read the next keys, or they
 * would be lost. If several users type, it can first take the lines of the others. Returns false if it does not seem to
 * read.
 */
static bool must_hold_keys(struct attached *attached)
{
	if (!attached->complete) {
		return false;
	}

	const int64_t now = ocre_now_ms();

	attached->held_since = attached->held_since ? attached->held_since : now;

	lock(attached->container);
	const int64_t last_time = attached->container->input_time;
	unlock(attached->container);

	return now - (last_time > attached->held_since ? last_time : attached->held_since) < HOLD_KEYS_MS;
}

/* Returns true if the user is gone */
static bool read_raw(struct attached *attached)
{
	struct ocre_line *line = &attached->line;

	/* Nothing can be lost, so do not read more than what the container takes */

	if (attached->complete) {
		return false;
	}

	ssize_t len = read(attached->stdin_fd, line->text, sizeof(line->text));
	if (len <= 0) {
		return is_gone(len);
	}

	if (!attached->container->interactive) {
		return false;
	}

	line->len = len;
	attached->complete = true;
	send_line(attached);

	return false;
}

static void show_echo(struct attached *attached)
{
	write_all(attached->stdout_fd, attached->echo, attached->echo_len, NULL);
	attached->echo_len = 0;
}

/* What is typed while a line waits for a container that does not read is lost, but not the end of its input */
static void type_key(struct attached *attached, char key)
{
	size_t echo_len;

	if (attached->complete) {
		attached->end = attached->end || key == CTRL_D;
		return;
	}

	if (sizeof(attached->echo) - attached->echo_len < OCRE_LINE_ECHO_MAX) {
		show_echo(attached);
	}

	attached->complete = ocre_util_line_type(&attached->line, key, attached->echo + attached->echo_len, &echo_len);
	attached->echo_len += echo_len;

	if (attached->complete && attached->waiter) {
		/* Here, the container writes its answer to the terminal itself, and can do it at once */

		show_echo(attached);
	}

	if (attached->complete) {
		send_line(attached);
	}
}

/* Returns true if the user wants to leave, or is gone. The caller has to show the echo. */
static bool read_keys(struct attached *attached)
{
	bool left = false;

	attached->active = false;

	/* If somebody pastes a long text, the output is not shown in the meantime. So this has an end. */

	for (int n = 0; n < KEYS_PER_ROUND && !left; n++) {
		char key;
		size_t len;
		char input[sizeof(key) + OCRE_DETACH_KEYS_MAX];

		if (attached->complete) {
			send_line(attached);
		}

		if (must_hold_keys(attached)) {
			return false;
		}

		/* One after the other, because each one can complete a line, and then the next one has to wait */

		const ssize_t typed = read(attached->stdin_fd, &key, sizeof(key));
		if (typed <= 0) {
			return is_gone(typed);
		}

		attached->active = true;
		left = ocre_util_detach_keys_match(&attached->keys, &key, sizeof(key), input, &len);

		for (size_t i = 0; i < len; i++) {
			if (input[i] == CTRL_C) {
				ocre_container_kill(attached->container, NULL);
				return left;
			}

			if (attached->container->interactive) {
				type_key(attached, input[i]);
			}
		}
	}

	return left;
}

#ifdef CAN_TYPE_INPUT
/* Returns true if the keys can be for the next command: the container has just started, and does not need an input */
static bool is_input_unwanted(const struct attached *attached)
{
	struct ocre_container *container = attached->container;

	lock(container);

	const bool unwanted = container->input >= 0 && !ocre_platform_local_is_wanted(container->input) &&
			      ocre_now_ms() - attached->start_time < UNWANTED_KEYS_MS;

	unlock(container);

	return unwanted;
}

/* For a container that is not detached. Returns false if there is no more. The caller has to show the echo. */
static bool send_typed(struct attached *attached)
{
	bool more = true;
	const bool terminal = ocre_platform_is_terminal(attached->stdin_fd);

	attached->active = false;

	if (terminal && is_input_unwanted(attached)) {
		/* This only tells the shell that its keys are for a container, so that nobody else takes them */

		char nothing = 0;
		const ssize_t len = ocre_platform_read_available(attached->stdin_fd, &nothing, 0);

		return !is_gone(len);
	}

	/* If somebody always has more, the wait for the container still has to look for other things */

	for (int i = 0; i < (terminal ? 2 * KEYS_PER_ROUND : 16); i++) {
		char key;
		struct ocre_line *line = &attached->line;

		if (attached->complete) {
			send_line(attached);
		}

		if (attached->complete && (!terminal || must_hold_keys(attached))) {
			/* Do not read more than what the container takes */

			return true;
		}

		if (!more) {
			return false;
		}

		/* One key after the other, because each one can complete a line, and then the next one has to wait */

		const ssize_t len = ocre_platform_read_available(attached->stdin_fd, terminal ? &key : line->text,
								 terminal ? sizeof(key) : sizeof(line->text));

		if (len < 0 && !is_gone(len)) {
			return true;
		}

		if (len < 0 && terminal) {
			/* The user is gone, and the caller is going to kill the container. With the end of its input,
			 * it could end by itself before this, as if nothing had happened.
			 */

			return false;
		}

		attached->active = len > 0;

		if (len <= 0 || !terminal) {
			/* Without a text, this is the end */

			line->len = len > 0 ? len : 0;
			attached->sent = 0;
			attached->complete = true;
			more = len > 0;
			continue;
		}

		/* After Ctrl-D, the container does not get them, but the caller still looks for Ctrl-C there */

		if (key != CTRL_C) {
			type_key(attached, key);
		}
	}

	return true;
}
#endif

int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys, struct ocre_error *error)
{
	int ret = 0;
	bool running;
	struct ocre_log_buffer *log;
	struct attached attached = {
		.container = container,
		.stdin_fd = stdin_fd,
		.stdout_fd = stdout_fd,
		.raw = detach_keys && !*detach_keys,
	};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container");
		return -1;
	}

	if (!attached.raw && ocre_util_detach_keys_parse(&attached.keys, detach_keys)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid keys '%s'. They are for example 'ctrl-x,d'",
			       detach_keys);
		return -1;
	}

	if (begin_reading(container, error)) {
		return -1;
	}

	running = get_log(container, &log);
	if (!running || !log) {
		ocre_error_set(error, running ? OCRE_ERROR_FAILED : OCRE_ERROR_NOT_RUNNING, "Container '%s' %s",
			       container->id, running ? "does not have logs" : "is not running");
		ocre_container_release(container);
		return -1;
	}

	/* Every one who is attached reads the log on their own. So nobody has to wait for the others. */

	struct ocre_log_position position = ocre_log_buffer_get_end(log);

	do {
		running = get_log(container, &log);

		int more = print_log(log, &position, NULL, running, stdout_fd, stderr_fd, error);

		const bool left = running && more >= 0 && (attached.raw ? read_raw(&attached) : read_keys(&attached));

		/* Before the output that the container writes as the answer */

		show_echo(&attached);

		if (more < 0) {
			ret = more == READER_IS_GONE ? 1 : -1;
		} else if (left) {
			ret = 1;
		} else if (running) {
			if (attached.complete) {
				send_line(&attached);
			}

			if (!more && !attached.active) {
				usleep(ATTACH_INTERVAL_US);
			}
		}
	} while (running && !ret);

	lock(container);
	leave_input_locked(&attached);
	unlock(container);

	ocre_container_release(container);

	return ret;
}

int ocre_container_set_foreground(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	lock(container);

	/* While it runs, they belong to who started it */

	const bool free = container->status != OCRE_CONTAINER_STATUS_UNKNOWN && !is_running_or_paused(container);

	if (free) {
		set_foreground_locked(container, stdout_fd, stderr_fd);
	}

	unlock(container);

	return free ? 0 : -1;
}

int ocre_container_set_input(struct ocre_container *container, int stdin_fd)
{
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	lock(container);

	const int ret = set_input_locked(container, stdin_fd);

	unlock(container);

	return ret;
}
