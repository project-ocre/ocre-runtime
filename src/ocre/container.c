/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <string.h>
#include <stdbool.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/runtime/vtable.h>

#include "ocre.h"
#include "container.h"
#include "util/string_array.h"
#include "util/volumes.h"

LOG_MODULE_REGISTER(container, CONFIG_OCRE_LOG_LEVEL);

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
	pthread_attr_t attr;
	struct thread_info *tinfo;
	char **argv;
	char **envp;
	int exit_code;
	struct waiter *waiting;		  /* Threads that wait for it to exit */
	int waiters;			  /* Threads in ocre_container_wait() */
	struct ocre_context *auto_remove; /* Remove from this context after it exits. NULL to keep it. */
};

struct container_thread_params {
	int (*func)(void *, sem_t *);
	struct ocre_container *container;
	sem_t *sem;
};

static void *container_thread(void *arg)
{
	int rc;
	struct container_thread_params *params = arg;
	struct ocre_container *container = params->container;

	/* Writing to a closed connection or pipe only fails with EPIPE in this thread, and in the ones that the
	 * container creates. Otherwise, the signal would end the whole process.
	 */

	sigset_t signals;
	sigemptyset(&signals);
	sigaddset(&signals, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &signals, NULL);

	/* Run the container */

	int result = params->func(container->runtime_context, params->sem);

	/* Exited */

	free(params);

	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return NULL;
	}

	/* Here is the **only** place where we should set the status to EXITED */

	container->status = OCRE_CONTAINER_STATUS_EXITED;
	container->exit_code = result;

	struct waiter *waiter;
	LL_FOREACH(container->waiting, waiter)
	{
		waiter->exit_code = result;
		waiter->exited = true;
	}
	container->waiting = NULL;

	LOG_INF("Container '%s' exited. Result is = %d", container->id, result);

	/* Notify any waiting threads */

	rc = pthread_cond_broadcast(&container->cond_stop);
	if (rc) {
		LOG_WRN("Failed to broadcast conditional variable: rc=%d", rc);
	}

	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
		return NULL;
	}

	/* Cast result int to void pointer so we can return it from the thread */

	return (void *)(intptr_t)result;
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
		 * Here is the only place where we should call pthread_join.
		 *
		 * If we later have pthread_join somewhere else, we should not have it here.
		 */

		int rc = pthread_join(container->thread, NULL);
		if (rc) {
			LOG_ERR("Failed to join thread: rc=%d", rc);
			return OCRE_CONTAINER_STATUS_UNKNOWN;
		}

		/* It looks like we should keep the attr available for the whole life of the thread */

		rc = pthread_attr_destroy(&container->attr);
		if (rc) {
			LOG_ERR("Failed to destroy thread attributes: rc=%d", rc);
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

/* The format is <source>:<destination>. The source is an absolute path or the name of a volume. */
static bool is_valid_mount(const char *mount)
{
	const char *colon = strchr(mount, ':');
	if (!colon) {
		LOG_ERR("Invalid mount format: '%s': must be <source>:<destination>", mount);
		return false;
	}

	if (mount[0] != '/') {
		char *name = strndup(mount, colon - mount);
		bool valid = ocre_is_valid_name(name);

		free(name);

		if (!valid) {
			LOG_ERR("Invalid mount format: '%s': source must be an absolute path or the name of a volume",
				mount);
			return false;
		}
	}

	if (colon[1] != '/') {
		LOG_ERR("Invalid mount format: '%s': destination must be absolute path", mount);
		return false;
	}

	/* We do not like anything to be mounted at '/'. We handle it with the 'filesystem' capability. */

	if (colon[2] == '\0') {
		LOG_ERR("Invalid mount format: '%s': destination must not be '/'", mount);
		return false;
	}

	return true;
}

struct ocre_container *ocre_container_create(const char *img_path, const char *workdir, const char *volumes_dir,
					     const char *runtime, const char *container_id, bool detached,
					     const struct ocre_container_args *arguments, int stdin_fd, int stdout_fd,
					     int stderr_fd)
{
	int rc;
	const char **capabilities = NULL;
	char **mounts = NULL;

	if (stdin_fd < 0) {
		stdin_fd = STDIN_FILENO;
	}
	if (stdout_fd < 0) {
		stdout_fd = STDOUT_FILENO;
	}
	if (stderr_fd < 0) {
		stderr_fd = STDERR_FILENO;
	}

	if (!runtime) {
		runtime = ocre_find_best_matching_runtime(img_path);
		if (!runtime) {
			LOG_ERR("Failed to find best matching runtime engine. Please specify a valid runtime engine.");
			return NULL;
		}

		LOG_INF("Selected runtime engine: %s", runtime);
	}

	for (const char **mount = arguments ? arguments->mounts : NULL; mount && *mount; mount++) {
		if (!is_valid_mount(*mount)) {
			return NULL;
		}
	}

	struct ocre_container *container = malloc(sizeof(struct ocre_container));

	if (!container) {
		LOG_ERR("Failed to allocate memory: errno=%d", errno);
		return NULL;
	}

	memset(container, 0, sizeof(struct ocre_container));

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

	if (arguments) {
		capabilities = arguments->capabilities;

		container->argv = string_array_deep_dup(arguments->argv);
		container->envp = string_array_deep_dup(arguments->envp);

		if ((!container->argv && arguments->argv) || (!container->envp && arguments->envp)) {
			goto error_free;
		}
	}

	container->runtime = ocre_get_runtime(runtime);
	if (!container->runtime) {
		LOG_ERR("Invalid runtime '%s'", runtime);
		goto error_free;
	}

	rc = pthread_mutex_init(&container->mutex, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize mutex: rc=%d", rc);
		goto error_free;
	}

	rc = pthread_cond_init(&container->cond_stop, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize stop conditional variable: rc=%d", rc);
		goto error_mutex;
	}

	rc = sem_init(&container->sem_start, 0, 0);
	if (rc) {
		LOG_ERR("Failed to initialize start semaphore: rc=%d, errno=%d", rc, errno);
		goto error_mutex;
	}

	/* The last thing that can fail before the runtime, because the volumes are not removed on failure */

	if (arguments && arguments->mounts) {
		mounts = volumes_resolve(volumes_dir, arguments->mounts);
		if (!mounts) {
			goto error_cond;
		}
	}

	container->runtime_context = container->runtime->create(
		container_id, img_path, workdir, capabilities, (const char **)container->argv,
		(const char **)container->envp, (const char **)mounts, stdin_fd, stdout_fd, stderr_fd);

	string_array_free(mounts);

	if (!container->runtime_context) {
		LOG_ERR("Failed to create container");
		goto error_cond;
	}

	container->status = OCRE_CONTAINER_STATUS_CREATED;

	container->detached = detached;

	LOG_INF("Created container '%s' with runtime '%s' (path '%s')", container->id, runtime, img_path);

	return container;

error_cond:
	rc = sem_destroy(&container->sem_start);
	if (rc) {
		LOG_ERR("Failed to deinitialize start semaphore: rc=%d", rc);
	}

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
	string_array_free(container->argv);
	string_array_free(container->envp);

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

	ocre_container_status_t status = ocre_container_status_locked(container);
	if (status != OCRE_CONTAINER_STATUS_STOPPED && status != OCRE_CONTAINER_STATUS_CREATED &&
	    status != OCRE_CONTAINER_STATUS_ERROR) {
		LOG_ERR("Cannot remove container '%s' because it is in use", container->id);
		pthread_mutex_unlock(&container->mutex);
		return -1;
	}

	/* It has already exited, but there can be other threads that are just about to know it */

	while (container->waiters) {
		rc = pthread_cond_wait(&container->cond_stop, &container->mutex);
		if (rc) {
			LOG_ERR("Failed to wait on stop conditional variable: rc=%d", rc);
			pthread_mutex_unlock(&container->mutex);
			return -1;
		}
	}

	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	container->runtime->destroy(container->runtime_context);

	rc = pthread_mutex_destroy(&container->mutex);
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

	string_array_free(container->argv);
	string_array_free(container->envp);

	LOG_INF("Removed container '%s'", container->id);

	free(container->id);
	free(container->image);
	free(container);

	return 0;
}

void ocre_container_set_auto_remove(struct ocre_container *container, struct ocre_context *context)
{
	container->auto_remove = context;
}

static int start_container(struct ocre_container *container, bool *in_use)
{
	int rc;
	rc = pthread_mutex_lock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	ocre_container_status_t status = ocre_container_status_locked(container);
	if (status != OCRE_CONTAINER_STATUS_CREATED && status != OCRE_CONTAINER_STATUS_STOPPED) {
		LOG_ERR("Container '%s' is not ready to run", container->id);
		*in_use = true;
		goto unlock_mutex;
	}

	rc = pthread_attr_init(&container->attr);
	if (rc) {
		LOG_ERR("Failed to initialize pthread attribute: rc=%d", rc);
		goto error_status;
	}

#ifdef CONFIG_OCRE_CONTAINER_STACK_SIZE
	rc = pthread_attr_setstacksize(&container->attr, CONFIG_OCRE_CONTAINER_STACK_SIZE);
	if (rc) {
		LOG_ERR("Failed to set the stack size: rc=%d", rc);
		goto error_attr;
	}
#endif

	struct container_thread_params *params;
	params = malloc(sizeof(struct container_thread_params));
	if (!params) {
		LOG_ERR("Failed to allocate memory (size=%zu) for thread parameters: errno=%d",
			sizeof(struct container_thread_params), errno);
		goto error_attr;
	}

	memset(params, 0, sizeof(struct container_thread_params));
	params->container = container;
	params->func = container->runtime->thread_execute;
	params->sem = &container->sem_start;
	container->status = OCRE_CONTAINER_STATUS_RUNNING;

	rc = pthread_create(&container->thread, &container->attr, container_thread, params);
	if (rc) {
		LOG_ERR("Failed to create thread: rc=%d", rc);
		goto error_params;
	}

	LOG_INF("Waiting for container '%s' to start", container->id);

	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
		return -1;
	}

	/* The container is already running, so we cannot give up if a signal interrupts us */

	do {
		rc = sem_wait(&container->sem_start);
	} while (rc && errno == EINTR);

	if (rc) {
		LOG_ERR("Failed to wait on start semaphore: rc=%d, errno=%d", rc, errno);
		return -1;
	}

	LOG_INF("Started container '%s' on runtime '%s'", container->id, container->runtime->runtime_name);

	if (!container->detached) {
		/* This will block until the container thread exits */

		if (ocre_container_wait(container, NULL)) {
			LOG_ERR("Failed to wait for container '%s'", container->id);
			return -1;
		}
	}

	return 0;

error_params:
	free(params);

error_attr:
	rc = pthread_attr_destroy(&container->attr);
	if (rc) {
		LOG_ERR("Failed to destroy thread attributes: rc=%d", rc);
	}

error_status:
	/* Only for a container that is not running, otherwise it could be removed while in use */

	LOG_INF("Setting container '%s' status to ERROR", container->id);
	container->status = OCRE_CONTAINER_STATUS_ERROR;

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return -1;
}

int ocre_container_start(struct ocre_container *container)
{
	bool in_use = false;

	if (!container) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	/* This does not change after the container is created, but the container can be gone after it is started */

	struct ocre_context *context = container->auto_remove;

	int rc = start_container(container, &in_use);

	/* If it was already running, it will be removed by who started it */

	if (context && !in_use && ocre_context_remove_container(context, container)) {
		LOG_ERR("Failed to automatically remove container");
		return -1;
	}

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

	if (container->status != OCRE_CONTAINER_STATUS_RUNNING) {
		LOG_ERR("Container '%s' is not running", container->id);
		goto unlock_mutex;
	}

	if (!container->runtime->stop) {
		LOG_ERR("Container '%s' does not support stop", container->id);
		goto unlock_mutex;
	}

	LOG_INF("Sending stop signal to container '%s'", container->id);

	ret = container->runtime->stop(container->runtime_context);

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

	if (container->status != OCRE_CONTAINER_STATUS_RUNNING) {
		LOG_ERR("Container '%s' is not running", container->id);
		goto unlock_mutex;
	}

	ret = container->runtime->kill(container->runtime_context);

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

	if (container->status != OCRE_CONTAINER_STATUS_RUNNING) {
		LOG_ERR("Container '%s' is not running", container->id);
		goto unlock_mutex;
	}

	if (!container->runtime->pause) {
		LOG_ERR("Container '%s' does not support pause", container->id);
		goto unlock_mutex;
	}

	LOG_INF("Sending pause signal to container '%s'", container->id);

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

	if (container->status == OCRE_CONTAINER_STATUS_UNKNOWN || container->status == OCRE_CONTAINER_STATUS_CREATED ||
	    container->status == OCRE_CONTAINER_STATUS_ERROR) {
		ret = -1;
		goto unlock_mutex;
	}

	container->waiters++;

	/* If it exits, somebody else could start it again before we get the mutex. So, the status is not enough. */

	struct waiter waiter = {.exit_code = container->exit_code, .exited = true};

	if (container->status == OCRE_CONTAINER_STATUS_RUNNING || container->status == OCRE_CONTAINER_STATUS_PAUSED) {
		waiter.exited = false;
		LL_PREPEND(container->waiting, &waiter);
	}

	while (!waiter.exited) {
		LOG_INF("Container '%s' is running", container->id);
		rc = pthread_cond_wait(&container->cond_stop, &container->mutex);
		if (rc) {
			LOG_ERR("Failed to wait on stop conditional variable: rc=%d", rc);
			LL_DELETE(container->waiting, &waiter);
			goto unlock_waiters;
		}
	}

	if (container->status == OCRE_CONTAINER_STATUS_EXITED) {
		LOG_INF("Container '%s' was exited", container->id);
		if (ocre_container_status_locked(container) != OCRE_CONTAINER_STATUS_STOPPED) {
			LOG_ERR("Container '%s' status did not go from exited to stopped", container->id);
			goto unlock_waiters;
		}
	}

	ret = 0;

	LOG_INF("Container '%s' was stopped", container->id);
	if (status) {
		*status = waiter.exit_code;
	}

unlock_waiters:
	container->waiters--;

	if (!container->waiters) {
		/* Someone could be waiting for us to remove the container */

		rc = pthread_cond_broadcast(&container->cond_stop);
		if (rc) {
			LOG_WRN("Failed to broadcast conditional variable: rc=%d", rc);
		}
	}

unlock_mutex:
	rc = pthread_mutex_unlock(&container->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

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

int ocre_container_logs(struct ocre_container *container, bool follow, int stdout_fd, int stderr_fd)
{
	(void)follow;
	(void)stdout_fd;
	(void)stderr_fd;

	if (!container) {
		LOG_ERR("Invalid container");
		return -1;
	}

	LOG_ERR("Container '%s' does not support logs", container->id);

	return -1;
}
