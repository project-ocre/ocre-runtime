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
#include <sys/socket.h>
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
#include <ocre/platform/log.h>
#include <ocre/platform/path.h>
#include <ocre/platform/stream.h>
#include <ocre/runtime/vtable.h>

#include "ocre.h"
#include "container.h"
#include "container_store.h"
#include "context.h"
#include "log_buffer.h"
#include "restart.h"
#include "util/detach_keys.h"
#include "util/line.h"
#include "util/string_array.h"
#include "volume.h"

LOG_MODULE_REGISTER(container, CONFIG_OCRE_LOG_LEVEL);

#define LOG_FOLLOW_INTERVAL_US 100000
#define ATTACH_INTERVAL_US     20000
#define CTRL_C		       0x03

/* For a container that has ended, but its thread did not tell this yet */
#define EXIT_TIMEOUT_MS	       1000

/* An output stream that is logged */
struct logged_stream {
	struct ocre_container *container;
	int number; /* 1 or 2 */
	int fd;	    /* What the container writes to. -1 if it uses another file descriptor. */
};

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
	bool detached;
	ocre_container_status_t status;
	pthread_mutex_t mutex;
	sem_t sem_start;
	pthread_cond_t cond_stop;
	void *runtime_context;
	pthread_t thread;
	char **argv;
	char **envp;
	int exit_code;
	struct waiter *waiting;		  /* Threads that wait for it to exit */
	int references;			  /* Who still uses this structure. The context is one of them. */
	int readers;			  /* Threads that read its log */
	struct ocre_context *auto_remove; /* Remove from this context after it exits. NULL to keep it. */
	const char *directory;		  /* Where it is saved. NULL if it is not. */
	bool starts_at_boot;		  /* The same as in the directory, once it was read */
	bool directory_read;
	struct restart restart;
	int64_t start_time;	     /* In milliseconds */
	int64_t restart_time;	     /* If it is restarting */
	bool starting;		     /* Nobody has waited yet until the runtime engine is ready */
	bool restarting;	     /* It is stopped, but its thread waits to run it again */
	bool stopped;		     /* The user does not want it to run anymore */
	bool removing;		     /* It has ended, and is about to remove itself */
	struct ocre_log_buffer *log; /* NULL until it is started, or if there are no logs */
	struct logged_stream logged[2];
	int foreground[2]; /* Where the output also goes to if it is not detached */
	int input;	   /* Our end of the input for who is attached. -1 if it has none. */
	int container_input;
	int empty_input; /* What it reads if it is detached and has no input. -1 if it is not. */
	int own_input;	 /* What it reads if it is not detached. Check ocre_container_set_input(). -1 if it has none. */
};

struct container_thread_params {
	int (*func)(void *, sem_t *);
	struct ocre_container *container;
	sem_t *sem;
	pthread_t previous; /* The thread of the last run */
	bool has_previous;
};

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

#ifdef CONFIG_OCRE_CONTAINER_LOG_IN_RAM

/* Called from the threads of the container. Returns false if who waits for the container does not read its output. */
static bool log_output(void *arg, const void *data, size_t len)
{
	const struct logged_stream *stream = arg;
	const struct ocre_container *container = stream->container;
	const char *bytes = data;

	if (container->log) {
		ocre_log_buffer_write(container->log, stream->number, data, len);
	}

	/* Somebody waits for the container, so they also want to see its output */

	while (!container->detached && len) {
		ssize_t written = write(container->foreground[stream->number - 1], bytes, len);
		if (written <= 0) {
			return written == 0 || errno != EPIPE;
		}

		bytes += written;
		len -= written;
	}

	return true;
}

static int open_logged_stream(struct logged_stream *stream)
{
	const struct ocre_platform_stream functions = {.write = log_output, .arg = stream};

	stream->fd = ocre_platform_open_stream(&functions);
	if (stream->fd < 0) {
		LOG_ERR("Failed to open the output of the container: errno=%d", errno);
	}

	return stream->fd;
}

/* Create the input for who attaches to the container. Returns the end for the container. */
static int open_input(struct ocre_container *container)
{
	int pair[2];

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) {
		LOG_ERR("Failed to create the input of the container: errno=%d", errno);
		return -1;
	}

	/* The user can type more than what the container reads */

	fcntl(pair[0], F_SETFL, O_NONBLOCK);

	container->input = pair[0];
	container->container_input = pair[1];

	return pair[1];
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

/* The container writes directly to our own output */
static int open_logged_stream(struct logged_stream *stream)
{
	return stream->number;
}

/* Nobody can attach to it */
static int open_input(struct ocre_container *container)
{
	return open_empty_input(container);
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
}

static void close_log(struct ocre_container *container)
{
	for (int i = 0; i < 2; i++) {
		if (container->logged[i].fd >= 0) {
			close(container->logged[i].fd);
		}
	}

	if (container->input >= 0) {
		close(container->input);
		close(container->container_input);
	}

	if (container->empty_input >= 0) {
		ocre_platform_close_empty_input(container->empty_input);
	}

	ocre_log_buffer_destroy(container->log);
}

static int64_t get_time_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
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

	int rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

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

	container->stopped = true;
	notify_all(container);

	/* Its thread is about to end. Somebody else could already start it after that. */

	while (container->restarting && container->stopped) {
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
static int set_start_at_boot_locked(struct ocre_container *container, bool start)
{
	if (!container->directory || container->starts_at_boot == start) {
		return 0;
	}

	if (ocre_container_store_set_restart(container->directory, start)) {
		LOG_ERR("Failed to save if container '%s' starts after a reset: errno=%d", container->id, errno);
		return -1;
	}

	container->starts_at_boot = start;

	return 0;
}

static void set_running_locked(struct ocre_container *container)
{
	container->status = OCRE_CONTAINER_STATUS_RUNNING;
	container->start_time = get_time_ms();
	container->starting = true;
}

/* The thread that waits for the container must not use the context after it has waited: somebody else could destroy the
 * context as soon as the container has ended. And nobody waits for a detached container. So the container removes
 * itself. Until then, the others see it as running.
 */
static void remove_itself_locked(struct ocre_container *container)
{
	/* Who still reads the log must not block the whole context */

	while (container->readers && !pthread_cond_wait(&container->cond_stop, &container->mutex)) {
	}

	pthread_mutex_unlock(&container->mutex);
	ocre_context_container_ended(container->auto_remove, container);
	pthread_mutex_lock(&container->mutex);

	container->removing = false;
}

/* Where the output goes to if the container is not detached. Negative for the one of this program. */
static void set_foreground_locked(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	container->foreground[0] = stdout_fd < 0 ? STDOUT_FILENO : stdout_fd;
	container->foreground[1] = stderr_fd < 0 ? STDERR_FILENO : stderr_fd;
}

/* Decide what comes after a run */
static void container_exited(struct ocre_container *container, int result)
{
	const int64_t now = get_time_ms();

	if (container->starting) {
		/* Nobody needed to know when it was ready. The next time, this must not count anymore. */

		sem_trywait(&container->sem_start);
		container->starting = false;
	}

	container->exit_code = result;

	/* This was only for one run. Who waited for it can be late, and then this would already be for the next one. */

	set_foreground_locked(container, -1, -1);

	LOG_INF("Container '%s' exited. Result is = %d", container->id, result);

	if (container->auto_remove) {
		container->status = OCRE_CONTAINER_STATUS_RUNNING;
		container->removing = true;
	} else if (!container->stopped && ocre_restart_next(&container->restart, result, now - container->start_time)) {
		LOG_INF("Container '%s' starts again in %d ms", container->id, container->restart.delay_ms);

		container->status = OCRE_CONTAINER_STATUS_STOPPED;
		container->restarting = true;
		container->restart_time = now + container->restart.delay_ms;
		notify_waiting_locked(container);
	}
}

static int create_thread(pthread_t *thread, struct container_thread_params *params);

/* The runtime engines expect a new thread for each run, and that the last one has ended before the container is
 * removed. So another thread does what comes next, and this one ends. Returns false if this one has to do it, because
 * there is no memory for another one, or if there is nothing left to do.
 */
static bool continue_in_new_thread_locked(struct ocre_container *container, struct container_thread_params *params)
{
	pthread_t thread;

	params->previous = pthread_self();
	params->has_previous = true;

	while ((container->restarting && !container->stopped) || container->removing) {
		int rc = create_thread(&thread, params);
		if (!rc) {
			container->thread = thread;
			return true;
		}

		if (container->removing || get_time_ms() >= container->restart_time) {
			LOG_WRN("Failed to create thread, using the same one: rc=%d", rc);
			break;
		}

		/* There can be memory when it is time to start */

		wait_until_locked(container, container->restart_time);
	}

	return false;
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
		pthread_mutex_unlock(&container->mutex);
	}

	return runs;
}

static void *container_thread(void *arg)
{
	bool runs = true;
	struct container_thread_params *params = arg;
	struct ocre_container *container = params->container;

	/* Writing to a closed connection or pipe only fails with EPIPE in this thread, and in the ones that the
	 * container creates. Otherwise, the signal would end the whole process.
	 */

	sigset_t signals;
	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &signals, NULL);

	/* The first time, ocre_container_start() has the mutex until the runtime engine is ready */

	if (params->has_previous) {
		/* It is about to end. This also frees its stack. */

		int rc = pthread_join(params->previous, NULL);
		if (rc) {
			LOG_ERR("Failed to join thread: rc=%d", rc);
		}

		pthread_mutex_lock(&container->mutex);

		runs = next_step_locked(container);
	}

	while (runs) {
		int result = params->func(container->runtime_context, params->sem);

		pthread_mutex_lock(&container->mutex);

		container_exited(container, result);

		if (continue_in_new_thread_locked(container, params)) {
			pthread_mutex_unlock(&container->mutex);
			return NULL;
		}

		runs = next_step_locked(container);
	}

	free(params);

	if (container->status != OCRE_CONTAINER_STATUS_UNKNOWN) {
		/* Here is the **only** place where we should set the status to EXITED. After this, somebody can wait
		 * for this thread with the mutex locked, so do not lock it again.
		 */

		container->status = OCRE_CONTAINER_STATUS_EXITED;
	}

	/* If it was removed, its ID can already be used again */

	notify_waiting_locked(container);

	release_locked(container);

	return NULL;
}

static ocre_container_status_t ocre_container_status_locked(struct ocre_container *container)
{
	if (!container) {
		LOG_ERR("Invalid container parameter");
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	if (container->status == OCRE_CONTAINER_STATUS_EXITED) {
		/* Need to join the thread to clean up resources and get exit status.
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

		/* Now the container is really stopped */

		container->status = OCRE_CONTAINER_STATUS_STOPPED;
	}

	return container->status;
}

static const char *ocre_find_best_matching_runtime(const char *image)
{
	static const char default_runtime[] = "wamr/wasip1";

	if (!image) {
		LOG_ERR("Image name cannot be NULL");
		return NULL;
	}

	/* TODO: find the runtime engine from the image manifest, and return the appropriate one */

	/* For now, we use "wamr/wasip1" as default */

	return default_runtime;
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

static int check_mount(const char *mount)
{
	char user[64];
	struct stat st;

	const char *error = ocre_check_mount(mount);
	if (error) {
		LOG_ERR("Invalid mount format: '%s': %s", mount, error);
		return -1;
	}

	char *source = strdup(mount);
	if (!source) {
		LOG_ERR("Failed to allocate memory for mount");
		return -1;
	}

	/* The check above only knows the text "/", but there are other ways to write it */

	char *path = strchr(source, ':');

	*path++ = '\0';
	path[strcspn(path, ":")] = '\0';

	if (!normalize(path) && !strcmp(path, "/")) {
		LOG_ERR("Invalid mount format: '%s': destination must not be '/'", mount);
		free(source);
		return -1;
	}

	if (mount[0] != '/') {
		/* A volume, which is in the working directory */

		free(source);
		return 0;
	}

	/* The runtime engine would fail later, but it does not tell why. The permissions can change, so this is also
	 * checked each time that a process loads the container to start it.
	 */

	const bool allowed = (!stat(source, &st) && !S_ISDIR(st.st_mode)) ||
			     ocre_platform_may_read_directory(source, user, sizeof(user));
	if (!allowed) {
		LOG_ERR("The user '%s' cannot read '%s'", user, source);
	}

	free(source);

	return allowed ? 0 : -1;
}

/* Get a device with its path in the shortest form. Then the length is the one of the path with the '=', so that it can
 * be compared with others.
 */
static char *normalize_device(const char *device, size_t *path_len)
{
	char *normalized = NULL;
	char *path = malloc(strlen(device) + 1);

	if (!path) {
		return NULL;
	}

	const char *driver = get_unescaped(path, device, '=');

	if (normalize(path)) {
		LOG_ERR("The path of '%s' is outside of the root directory", device);
		goto finish;
	}

	normalized = malloc(2 * strlen(path) + strlen(driver) + 1);
	if (normalized) {
		char *end = put_escaped(normalized, path, strlen(path));

		strcpy(end, driver);
		*path_len = end - normalized + 1;
	}

finish:
	free(path);

	return normalized;
}

/* Check the source of a directory or file of the host. The runtime engine only needs it when the container starts, but
 * the user has to know about a mistake now.
 */
static bool has_source(const char *driver)
{
	static const char prefix[] = "bind,src=";
	struct stat st;

	if (strncmp(driver, prefix, strlen(prefix))) {
		return true;
	}

	char *source = malloc(strlen(driver) + 1);
	if (!source) {
		return false;
	}

	get_unescaped(source, driver + strlen(prefix), ',');

	/* On Zephyr, stat() does not work for "/" */

	const bool exists = !strcmp(source, "/") || !stat(source, &st);
	if (!exists) {
		LOG_ERR("Cannot use '%s': %d", source, -errno);
	}

	free(source);

	return exists;
}

/* Add a device to a list that has enough room. Each path can only be used once. */
static int add_device(char **devices, const char *device, bool saved, bool replace)
{
	size_t len;
	char *normalized = normalize_device(device, &len);

	if (!normalized) {
		return -1;
	}

	/* The source of a saved container could be there later, for example a memory card */

	if (!saved && !has_source(normalized + len)) {
		free(normalized);
		return -1;
	}

	for (; *devices; devices++) {
		if (strncmp(*devices, normalized, len)) {
			continue;
		}

		if (!replace) {
			LOG_ERR("Something else is mounted on '%.*s'", (int)len - 1, normalized);
			free(normalized);
			return -1;
		}

		free(*devices);
		break;
	}

	*devices = normalized;

	return 0;
}

/* Add a directory or a file of the host, with the driver "bind" */
static int add_bind(char **devices, const char *path, size_t path_len, const char *source, size_t source_len,
		    bool read_only, bool saved)
{
	int rc = -1;
	char *absolute = NULL;
	char *device = NULL;
	char *copy = strndup(source, source_len);

	if (copy) {
		/* It is relative if it is in the working directory, and this one is relative */

		absolute = ocre_platform_absolute_path(copy);
	}

	if (absolute) {
		device = malloc(2 * (path_len + strlen(absolute)) + sizeof("=bind,src=,ro"));
	}

	if (device) {
		char *end = put_escaped(device, path, path_len);

		end += sprintf(end, "=bind,src=");
		strcpy(put_escaped(end, absolute, strlen(absolute)), read_only ? ",ro" : "");

		/* Older versions allowed two mounts with the same path, and the container only saw the last one */

		rc = add_device(devices, device, saved, saved);
	} else {
		LOG_ERR("Failed to prepare the mount of '%.*s': errno=%d", (int)source_len, source, errno);
	}

	free(device);
	free(absolute);
	free(copy);

	return rc;
}

/* Make the list of everything that the container can access: its root directory, which can be NULL, the mounts, and its
 * devices. For the runtime engine, all of them are devices.
 */
static char **make_devices(const char *rootfs, const char **mounts, const char **devices, bool saved)
{
	/* The sizes count the NULL at the end too, but they are 0 if there is no array */

	const size_t size = ocre_util_string_array_size(mounts) + ocre_util_string_array_size(devices) + 2;

	char **all = calloc(size, sizeof(char *));
	if (!all) {
		LOG_ERR("Failed to allocate memory for the devices");
		return NULL;
	}

	if (rootfs && add_bind(all, "/", 1, rootfs, strlen(rootfs), false, saved)) {
		goto error;
	}

	for (; mounts && *mounts; mounts++) {
		const char *path = strchr(*mounts, ':') + 1;
		const size_t len = strcspn(path, ":");

		if (add_bind(all, path, len, *mounts, path - *mounts - 1, path[len], saved)) {
			goto error;
		}
	}

	for (; devices && *devices; devices++) {
		if (add_device(all, *devices, saved, false)) {
			goto error;
		}
	}

	return all;

error:
	ocre_util_string_array_free(all);

	return NULL;
}

struct ocre_container *ocre_container_create(const char *img_path, const char *rootfs, const char *context_workdir,
					     const char *volumes_dir, void *shared_heap, size_t shared_heap_size,
					     const char *container_id, bool detached,
					     const struct ocre_container_args *arguments, bool saved, bool usable)
{
	static const struct ocre_container_args none = {0};
	int rc;
	char **devices = NULL;
	char **mounts = NULL;

	if (!usable) {
		arguments = &none;
	}

	const char *runtime = arguments->runtime;
	int stdin_fd = arguments->stdin_fd;
	int stdout_fd = arguments->stdout_fd;
	int stderr_fd = arguments->stderr_fd;

	if (usable && !runtime) {
		runtime = ocre_find_best_matching_runtime(img_path);
		if (!runtime) {
			LOG_ERR("Failed to find best matching runtime engine. Please specify a valid runtime engine.");
			return NULL;
		}

		LOG_INF("Selected runtime engine: %s", runtime);
	}

	for (const char **mount = arguments->mounts; mount && *mount; mount++) {
		if (check_mount(*mount)) {
			return NULL;
		}
	}

	for (const char **device = arguments->devices; device && *device; device++) {
		const char *error = ocre_check_device(*device);
		if (error) {
			LOG_ERR("Invalid device format: '%s': %s", *device, error);
			return NULL;
		}
	}

	struct ocre_container *container = malloc(sizeof(struct ocre_container));

	if (!container) {
		LOG_ERR("Failed to allocate memory: errno=%d", errno);
		return NULL;
	}

	memset(container, 0, sizeof(struct ocre_container));

	for (int i = 0; i < 2; i++) {
		container->logged[i] = (struct logged_stream){.container = container, .number = i + 1, .fd = -1};
		container->foreground[i] = i + 1;
	}

	container->input = -1;
	container->empty_input = -1;
	container->own_input = -1;
	container->references = 1;

	if (ocre_restart_parse(arguments->restart, &container->restart)) {
		LOG_ERR("Invalid restart policy '%s'", arguments->restart);
		goto error_free;
	}

	/* Strip the image name from the path, just to make it look nicer */

	const char *image = strrchr(img_path, '/');
	if (image) {
		image++;
	} else {
		image = img_path;
	}

	container->image = strdup(image);
	if (!container->image) {
		LOG_ERR("Failed to allocate memory for image: errno=%d", errno);
		goto error_free;
	}

	container->id = strdup(container_id);
	if (!container->id) {
		LOG_ERR("Failed to allocate memory for id: errno=%d", errno);
		goto error_free;
	}

	/* Duplicate the arguments */

	container->argv = ocre_util_string_array_deep_dup(arguments->argv);
	container->envp = ocre_util_string_array_deep_dup(arguments->envp);

	if ((!container->argv && arguments->argv) || (!container->envp && arguments->envp)) {
		goto error_free;
	}

	container->runtime = usable ? ocre_get_runtime(runtime) : NULL;
	if (usable && !container->runtime) {
		LOG_ERR("Invalid runtime engine '%s'", runtime);
		goto error_free;
	}

	rc = pthread_mutex_init(&container->mutex, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize mutex: rc=%d", rc);
		goto error_free;
	}

	rc = init_condition(&container->cond_stop);
	if (rc) {
		LOG_ERR("Failed to initialize stop conditional variable: rc=%d", rc);
		goto error_mutex;
	}

	rc = sem_init(&container->sem_start, 0, 0);
	if (rc) {
		LOG_ERR("Failed to initialize start semaphore: rc=%d, errno=%d", rc, errno);
		goto error_cond;
	}

	container->detached = detached;

	if (!usable) {
		container->status = OCRE_CONTAINER_STATUS_ERROR;
		return container;
	}

	if (stdin_fd <= 0) {
		if (!detached) {
			stdin_fd = open_own_input(container);
		} else {
			stdin_fd = arguments->interactive ? open_input(container) : open_empty_input(container);
		}
	}
	if (stdout_fd <= 0) {
		stdout_fd = open_logged_stream(&container->logged[0]);
	}
	if (stderr_fd <= 0) {
		stderr_fd = open_logged_stream(&container->logged[1]);
	}
	if (stdin_fd < 0 || stdout_fd < 0 || stderr_fd < 0) {
		goto error_sem;
	}

	/* The last thing that can fail before the runtime engine, because the volumes are not removed on failure */

	if (arguments->mounts) {
		mounts = ocre_volume_resolve_mounts(volumes_dir, arguments->mounts);
		if (!mounts) {
			goto error_sem;
		}
	}

	devices = make_devices(rootfs, (const char **)mounts, arguments->devices, saved);
	ocre_util_string_array_free(mounts);

	if (!devices) {
		goto error_sem;
	}

	container->runtime_context = container->runtime->create(
		container_id, img_path, context_workdir, arguments->capabilities, (const char **)container->argv,
		(const char **)container->envp, (const char **)devices, shared_heap, shared_heap_size, stdin_fd,
		stdout_fd, stderr_fd);

	ocre_util_string_array_free(devices);

	if (!container->runtime_context) {
		LOG_ERR("Failed to create container");
		goto error_sem;
	}

	container->status = OCRE_CONTAINER_STATUS_CREATED;

	LOG_INF("Created container '%s' with runtime engine '%s' (path '%s')", container->id, runtime, img_path);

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

	free(container->image);
	free(container->id);
	free(container);

	return NULL;
}

int ocre_container_destroy(struct ocre_container *container)
{
	if (!container) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	cancel_restart_locked(container);

	ocre_container_status_t status = ocre_container_status_locked(container);
	if (status != OCRE_CONTAINER_STATUS_STOPPED && status != OCRE_CONTAINER_STATUS_CREATED &&
	    status != OCRE_CONTAINER_STATUS_ERROR &&
	    !(container->removing && pthread_equal(container->thread, pthread_self()))) {
		LOG_ERR("Cannot remove container '%s' because it is in use", container->id);
		pthread_mutex_unlock(&container->mutex);
		return -1;
	}

	/* From now on, nobody can use it. It has already exited, but there can be other threads that are just about to
	 * know it.
	 */

	container->status = OCRE_CONTAINER_STATUS_UNKNOWN;

	while (container->readers) {
		rc = pthread_cond_wait(&container->cond_stop, &container->mutex);
		if (rc) {
			LOG_ERR("Failed to wait on stop conditional variable: rc=%d", rc);
			break;
		}
	}

	if (container->runtime) {
		container->runtime->destroy(container->runtime_context);
	}

	close_input(container);
	close_log(container);

	ocre_util_string_array_free(container->argv);
	ocre_util_string_array_free(container->envp);

	LOG_INF("Removed container '%s'", container->id);

	release_locked(container);

	return 0;
}

void ocre_container_hold(struct ocre_container *container)
{
	pthread_mutex_lock(&container->mutex);
	container->references++;
	pthread_mutex_unlock(&container->mutex);
}

void ocre_container_release(struct ocre_container *container)
{
	if (!container) {
		return;
	}

	int rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return;
	}

	release_locked(container);
}

void ocre_container_set_auto_remove(struct ocre_container *container, struct ocre_context *context)
{
	container->auto_remove = context;
}

void ocre_container_set_directory(struct ocre_container *container, const char *directory)
{
	pthread_mutex_lock(&container->mutex);

	container->directory = directory;

	if (directory && !container->directory_read) {
		/* After an error, it is not known. Then the next start writes it again. */

		const int restart = ocre_container_store_get_restart(directory);

		container->starts_at_boot = restart == 1;
		container->directory_read = restart >= 0;
	}

	pthread_mutex_unlock(&container->mutex);
}

static int create_thread(pthread_t *thread, struct container_thread_params *params)
{
#ifdef CONFIG_OCRE_CONTAINER_STACK_SIZE
	pthread_attr_t attr;

	int rc = pthread_attr_init(&attr);
	if (rc) {
		return rc;
	}

	rc = pthread_attr_setstacksize(&attr, CONFIG_OCRE_CONTAINER_STACK_SIZE);
	if (!rc) {
		rc = pthread_create(thread, &attr, container_thread, params);
	}

	pthread_attr_destroy(&attr);

	return rc;
#else
	/* In Zephyr, the stack belongs to the attributes. Without them, it is freed together with the thread. */

	return pthread_create(thread, NULL, container_thread, params);
#endif
}

/* The container can be removed while this waits, so the caller has to hold it */
static int wait_locked(struct ocre_container *container, int *status)
{
	if (container->status == OCRE_CONTAINER_STATUS_UNKNOWN || container->status == OCRE_CONTAINER_STATUS_CREATED ||
	    container->status == OCRE_CONTAINER_STATUS_ERROR) {
		return -1;
	}

	/* If it exits, somebody else could start it again before we get the mutex. So, the status is not enough. */

	struct waiter waiter = {.exit_code = container->exit_code, .exited = true};

	if (container->status == OCRE_CONTAINER_STATUS_RUNNING || container->status == OCRE_CONTAINER_STATUS_PAUSED) {
		waiter.exited = false;

		/* cppcheck-suppress autoVariables ; it is not in the list anymore when this function returns */
		LL_PREPEND(container->waiting, &waiter);
	}

	while (!waiter.exited) {
		LOG_INF("Container '%s' is running", container->id);
		int rc = pthread_cond_wait(&container->cond_stop, &container->mutex);
		if (rc) {
			LOG_ERR("Failed to wait on stop conditional variable: rc=%d", rc);
			LL_DELETE(container->waiting, &waiter);
			return -1;
		}
	}

	if (container->status == OCRE_CONTAINER_STATUS_EXITED) {
		LOG_INF("Container '%s' was exited", container->id);
		if (ocre_container_status_locked(container) != OCRE_CONTAINER_STATUS_STOPPED) {
			LOG_ERR("Container '%s' status did not go from exited to stopped", container->id);
			return -1;
		}
	}

	LOG_INF("Container '%s' was stopped", container->id);
	if (status) {
		*status = waiter.exit_code;
	}

	return 0;
}

/* not_started tells that the container could be started later. Otherwise it runs, or is already removed. */
static int start_container(struct ocre_container *container, bool *not_started)
{
	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	cancel_restart_locked(container);

	ocre_container_status_t status = ocre_container_status_locked(container);
	if (status != OCRE_CONTAINER_STATUS_CREATED && status != OCRE_CONTAINER_STATUS_STOPPED) {
		LOG_ERR("Container '%s' is not ready to run", container->id);
		goto unlock_mutex;
	}

	*not_started = true;

	/* Before it runs, because it could reset the device */

	const bool started_at_boot = container->starts_at_boot;

	if ((container->restart.policy == RESTART_ALWAYS || container->restart.policy == RESTART_UNLESS_STOPPED) &&
	    set_start_at_boot_locked(container, true)) {
		goto unlock_mutex;
	}

	struct container_thread_params *params;
	params = malloc(sizeof(struct container_thread_params));
	if (!params) {
		LOG_ERR("Failed to allocate memory (size=%zu) for thread parameters: errno=%d",
			sizeof(struct container_thread_params), errno);
		goto error_status;
	}

	memset(params, 0, sizeof(struct container_thread_params));
	params->container = container;
	params->func = container->runtime->thread_execute;
	params->sem = &container->sem_start;

	container->stopped = false;
	container->restart.retries = 0;
	container->restart.delay_ms = 0;
	set_running_locked(container);

	start_log(container);

	rc = create_thread(&container->thread, params);
	if (rc) {
		LOG_ERR("Failed to create thread: rc=%d", rc);
		goto error_params;
	}

	/* The thread also uses the container */

	container->references++;
	*not_started = false;

	LOG_INF("Waiting for container '%s' to start", container->id);

	int ret = wait_until_ready_locked(container);
	if (!ret) {
		LOG_INF("Started container '%s' on runtime '%s'", container->id, container->runtime->runtime_name);

		if (!container->detached) {
			/* This will block until the container thread exits */

			ret = wait_locked(container, NULL);
			if (ret) {
				LOG_ERR("Failed to wait for container '%s'", container->id);
			}
		}
	}

	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
		return -1;
	}

	return ret;

error_params:
	container->starting = false;
	free(params);

error_status:
	/* It can work the next time, for example when another container has ended and there is memory again */

	container->status = status;
	set_foreground_locked(container, -1, -1);

	if (!started_at_boot) {
		set_start_at_boot_locked(container, false);
	}

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return -1;
}

int ocre_container_start(struct ocre_container *container)
{
	bool not_started = false;

	if (!container) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	/* It can remove itself before we are done with it */

	ocre_container_hold(container);

	struct ocre_context *context = container->auto_remove;

	int rc = start_container(container, &not_started);

	/* If it runs, it removes itself when it ends. Nobody else does it for one that could not be started. After it
	 * was removed, do not use the context: it can be gone too.
	 */

	if (context && not_started && ocre_context_remove_container(context, container)) {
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

	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	ocre_container_status_t status = ocre_container_status_locked(container);

	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	return status;
}

static bool is_running_or_paused(const struct ocre_container *container)
{
	return !container->removing && (container->status == OCRE_CONTAINER_STATUS_RUNNING ||
					container->status == OCRE_CONTAINER_STATUS_PAUSED);
}

/* A paused container cannot end. To be called after asking for it, so the container does not do anything else first. */
static int continue_locked(struct ocre_container *container)
{
	if (container->status != OCRE_CONTAINER_STATUS_PAUSED) {
		return 0;
	}

	int rc = container->runtime->unpause(container->runtime_context);
	if (rc) {
		LOG_ERR("Failed to unpause container '%s': rc=%d", container->id, rc);
		return rc;
	}

	container->status = OCRE_CONTAINER_STATUS_RUNNING;

	return 0;
}

/* Returns false if the container is still running after some time */
static bool wait_for_exit_locked(struct ocre_container *container)
{
	struct waiter waiter = {.exited = false};
	const int64_t deadline = get_time_ms() + EXIT_TIMEOUT_MS;

	/* cppcheck-suppress autoVariables ; it is not in the list anymore when this function returns */
	LL_PREPEND(container->waiting, &waiter);

	while (!waiter.exited && !wait_until_locked(container, deadline)) {
	}

	if (!waiter.exited) {
		LL_DELETE(container->waiting, &waiter);
	}

	return waiter.exited;
}

/* The user does not want the container to run anymore. Returns what the function of the runtime engine returned. */
static int end_locked(struct ocre_container *container, int (*end)(void *runtime_context))
{
	wait_until_ready_locked(container);

	container->stopped = true;

	int rc = end(container->runtime_context);
	if (!rc) {
		return continue_locked(container);
	}

	if (container->status == OCRE_CONTAINER_STATUS_RUNNING && container->restart.policy != RESTART_NO &&
	    wait_for_exit_locked(container)) {
		/* It had just ended by itself, and now it does not start again */

		return 0;
	}

	return rc;
}

/* Returns 0 if this also stays so after a reset */
static int stopped_by_user_locked(struct ocre_container *container)
{
	return container->restart.policy == RESTART_UNLESS_STOPPED ? set_start_at_boot_locked(container, false) : 0;
}

int ocre_container_stop(struct ocre_container *container)
{
	int ret = -1;
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	if (cancel_restart_locked(container)) {
		ret = stopped_by_user_locked(container);
		goto unlock_mutex;
	}

	if (!is_running_or_paused(container)) {
		/* It can have ended just now, and the end of the context tries it with all of them. So this is not an
		 * error for the log, and the caller knows it.
		 */

		LOG_INF("Container '%s' is not running", container->id);
		goto unlock_mutex;
	}

	if (!container->runtime->stop) {
		LOG_ERR("Container '%s' does not support stop", container->id);
		goto unlock_mutex;
	}

	LOG_INF("Sending stop signal to container '%s'", container->id);

	ret = end_locked(container, container->runtime->stop);
	if (!ret) {
		ret = stopped_by_user_locked(container);
	}

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return ret;
}

int ocre_container_kill(struct ocre_container *container)
{
	int ret = -1;
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	if (cancel_restart_locked(container)) {
		ret = stopped_by_user_locked(container);
		goto unlock_mutex;
	}

	if (!is_running_or_paused(container)) {
		LOG_INF("Container '%s' is not running", container->id);
		goto unlock_mutex;
	}

	ret = end_locked(container, container->runtime->kill);
	if (!ret) {
		ret = stopped_by_user_locked(container);
	}

	LOG_INF("Sent kill signal to container '%s'", container->id);

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return ret;
}

int ocre_container_pause(struct ocre_container *container)
{
	int ret = -1;
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	if (container->status != OCRE_CONTAINER_STATUS_RUNNING || container->removing) {
		LOG_ERR("Container '%s' is not running", container->id);
		goto unlock_mutex;
	}

	if (!container->runtime->pause) {
		LOG_ERR("Container '%s' does not support pause", container->id);
		goto unlock_mutex;
	}

	LOG_INF("Sending pause signal to container '%s'", container->id);

	wait_until_ready_locked(container);

	ret = container->runtime->pause(container->runtime_context);

	if (ret) {
		LOG_ERR("Failed to pause container '%s': rc=%d", container->id, ret);
		goto unlock_mutex;
	}

	container->status = OCRE_CONTAINER_STATUS_PAUSED;

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return ret;
}

int ocre_container_unpause(struct ocre_container *container)
{
	int ret = -1;
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	if (container->status != OCRE_CONTAINER_STATUS_PAUSED) {
		LOG_ERR("Container '%s' is not paused", container->id);
		goto unlock_mutex;
	}

	if (!container->runtime->unpause) {
		LOG_ERR("Container '%s' does not support unpause", container->id);
		goto unlock_mutex;
	}

	LOG_INF("Sending unpause signal to container '%s'", container->id);

	ret = container->runtime->unpause(container->runtime_context);

	if (ret) {
		LOG_ERR("Failed to unpause container '%s': rc=%d", container->id, ret);
		goto unlock_mutex;
	}

	container->status = OCRE_CONTAINER_STATUS_RUNNING;

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return ret;
}

int ocre_container_wait(struct ocre_container *container, int *status)
{
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	int rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	/* It can be removed before this thread runs again */

	container->references++;

	int ret = wait_locked(container, status);

	release_locked(container);

	return ret;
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

/* Nobody is there anymore to type something. Otherwise, it only means that nothing was typed. */
static bool is_gone(ssize_t len)
{
	return len < 0 && errno != EAGAIN && errno != EINTR;
}

/* Nobody reads what we write anymore. For example, "head" only wants the first lines. This is not an error. */
#define READER_IS_GONE (-2)

static int write_all(int fd, const char *data, size_t len)
{
	while (len) {
		ssize_t written = write(fd, data, len);
		if (written < 0 && errno == EPIPE) {
			return READER_IS_GONE;
		}

		if (written < 0) {
			LOG_ERR("Failed to write the logs: errno=%d", errno);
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
		     const struct ocre_log_position *end, bool running, int stdout_fd, int stderr_fd)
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

		int rc = write_all(stream == 1 ? stdout_fd : stderr_fd, data, len);
		if (rc) {
			return rc;
		}
	}

	return 1;
}

/* From now on, nobody can remove the container until end_reading() */
static int begin_reading(struct ocre_container *container)
{
	if (container->logged[0].fd < 0 && container->logged[1].fd < 0) {
		LOG_ERR("Container '%s' does not have logs", container->id);
		return -1;
	}

	int rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	const bool exists = container->status != OCRE_CONTAINER_STATUS_UNKNOWN && !container->removing;

	if (exists) {
		container->readers++;
	}

	pthread_mutex_unlock(&container->mutex);

	return exists ? 0 : -1;
}

static void end_reading(struct ocre_container *container)
{
	pthread_mutex_lock(&container->mutex);

	container->readers--;

	if (!container->readers) {
		/* Somebody could be waiting for us to remove the container */

		notify_all(container);
	}

	pthread_mutex_unlock(&container->mutex);
}

/* If it is not running, and not about to start again, then everything is already in the log */
static bool get_log(struct ocre_container *container, struct ocre_log_buffer **log)
{
	pthread_mutex_lock(&container->mutex);

	const bool running = is_running_or_paused(container) || (container->restarting && !container->stopped);

	*log = container->log;

	pthread_mutex_unlock(&container->mutex);

	return running;
}

int ocre_container_logs(struct ocre_container *container, bool follow, int stdin_fd, int stdout_fd, int stderr_fd)
{
	int ret = 0;
	bool running;
	struct ocre_log_buffer *log;
	struct ocre_log_position position = {0};

	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	if (begin_reading(container)) {
		return -1;
	}

	do {
		char keys[16];

		running = get_log(container, &log) && follow;

		/* Without follow, this is about what is in the log now. A container that writes faster than its log is
		 * printed would keep us here forever.
		 */

		const struct ocre_log_position end = !follow && log ? ocre_log_buffer_get_end(log) : position;

		ret = log ? print_log(log, &position, follow ? NULL : &end, running, stdout_fd, stderr_fd) : 0;

		if (running) {
			ssize_t len = stdin_fd >= 0 ? read(stdin_fd, keys, sizeof(keys)) : 0;

			running = len <= 0 ? !is_gone(len) : !memchr(keys, CTRL_C, len);
		}

		if (running && !ret) {
			usleep(LOG_FOLLOW_INTERVAL_US);
		}
	} while (running && ret >= 0);

	end_reading(container);

	return ret < 0 && ret != READER_IS_GONE ? -1 : 0;
}

/* Who is attached to a container */
struct attached {
	struct ocre_container *container;
	int stdin_fd;
	int stdout_fd;
	bool raw; /* The input is not a terminal, so there are no keys and no lines */
	struct ocre_detach_keys keys;
	struct ocre_line line;
	size_t sent; /* How much of a complete line the container has already got */
	bool complete;
};

/* Send the line to the container. If it does not read, we try again later. */
static void send_line(struct attached *attached)
{
	struct ocre_line *line = &attached->line;

	ssize_t len = write(attached->container->input, line->text + attached->sent, line->len - attached->sent);
	attached->sent += len > 0 ? len : 0;

	if (attached->sent == line->len) {
		attached->complete = false;
		attached->sent = 0;
		line->len = 0;
	}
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

	if (attached->container->input >= 0) {
		line->len = len;
		attached->complete = true;
		send_line(attached);
	}

	return false;
}

/* Returns true if the user wants to leave, or is gone */
static bool read_keys(struct attached *attached)
{
	size_t len;
	char keys[8];
	char input[sizeof(keys) + OCRE_DETACH_KEYS_MAX];

	ssize_t typed = read(attached->stdin_fd, keys, sizeof(keys));
	if (typed <= 0) {
		return is_gone(typed);
	}

	bool left = ocre_util_detach_keys_match(&attached->keys, keys, typed, input, &len);

	for (size_t i = 0; i < len; i++) {
		char echo[OCRE_LINE_ECHO_MAX];
		size_t echo_len;

		if (input[i] == CTRL_C) {
			ocre_container_kill(attached->container);
			break;
		}

		/* What is typed while a line waits for the container is lost, except for the keys above */

		if (attached->container->input < 0 || attached->complete) {
			continue;
		}

		attached->complete = ocre_util_line_type(&attached->line, input[i], echo, &echo_len);
		write_all(attached->stdout_fd, echo, echo_len);

		if (attached->complete) {
			send_line(attached);
		}
	}

	return left;
}

int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys)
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

	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	if (!attached.raw && ocre_util_detach_keys_parse(&attached.keys, detach_keys)) {
		LOG_ERR("Invalid keys '%s'", detach_keys);
		return -1;
	}

	if (begin_reading(container)) {
		return -1;
	}

	if (!get_log(container, &log) || !log) {
		LOG_ERR("Container '%s' is not running, or has no logs", container->id);
		end_reading(container);
		return -1;
	}

	/* Every one who is attached reads the log on their own. So nobody has to wait for the others. */

	struct ocre_log_position position = ocre_log_buffer_get_end(log);

	do {
		running = get_log(container, &log);

		int more = print_log(log, &position, NULL, running, stdout_fd, stderr_fd);

		if (more < 0) {
			ret = more == READER_IS_GONE ? 1 : -1;
		} else if (running && (attached.raw ? read_raw(&attached) : read_keys(&attached))) {
			ret = 1;
		} else if (running) {
			if (attached.complete) {
				send_line(&attached);
			}

			if (!more) {
				usleep(ATTACH_INTERVAL_US);
			}
		}
	} while (running && !ret);

	end_reading(container);

	return ret;
}

int ocre_container_set_foreground(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	pthread_mutex_lock(&container->mutex);

	/* While it runs, they belong to who started it */

	const bool free = container->status != OCRE_CONTAINER_STATUS_UNKNOWN && !is_running_or_paused(container);

	if (free) {
		set_foreground_locked(container, stdout_fd, stderr_fd);
	}

	pthread_mutex_unlock(&container->mutex);

	return free ? 0 : -1;
}

int ocre_container_set_input(struct ocre_container *container, int stdin_fd)
{
	int ret = -1;

	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	pthread_mutex_lock(&container->mutex);

	if (container->status == OCRE_CONTAINER_STATUS_UNKNOWN) {
		LOG_DBG("Container '%s' was removed", container->id);
	} else if (container->own_input < 0) {
		LOG_ERR("The input of container '%s' cannot be changed", container->id);
#ifdef CONFIG_OCRE_CONTAINER_INPUT
	} else {
		ret = change_own_input(container, stdin_fd);
#endif
	}

	pthread_mutex_unlock(&container->mutex);

	return ret;
}
