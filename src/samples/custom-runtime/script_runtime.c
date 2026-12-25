/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "script_runtime.h"

/* One for each container, from create() to destroy() */
struct script {
	FILE *image;
	int stdout_fd;
	int stderr_fd;
	pthread_mutex_t mutex; /* Protects what is below, because kill() is called from another thread */
	pthread_cond_t cond;   /* Signaled when killed changes to true */
	bool running;
	bool killed;
};

/* Wait until the container is killed, but not longer than this. Use 0 to only check it. */
static bool killed_within(struct script *script, int seconds)
{
	struct timespec deadline;
	clock_gettime(CLOCK_MONOTONIC, &deadline);
	deadline.tv_sec += seconds;

	pthread_mutex_lock(&script->mutex);

	while (!script->killed && !pthread_cond_timedwait(&script->cond, &script->mutex, &deadline)) {
	}

	bool killed = script->killed;

	pthread_mutex_unlock(&script->mutex);

	return killed;
}

/* If nobody reads from a pipe, this can block, and then the container cannot be killed. A real runtime engine needs a
 * way to interrupt it.
 */
static bool print(int fd, const char *text)
{
	ssize_t len = strlen(text);

	return write(fd, text, len) == len;
}

static int run(struct script *script)
{
	char line[128];
	int number;

	/* It can be started more than once */

	rewind(script->image);

	while (!killed_within(script, 0) && fgets(line, sizeof(line), script->image)) {
		bool too_long = !strchr(line, '\n') && !feof(script->image);

		if (!too_long && !strncmp(line, "echo ", strlen("echo "))) {
			if (!print(script->stdout_fd, line + strlen("echo "))) {
				return OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT);
			}
		} else if (!too_long && sscanf(line, "sleep %9d", &number) == 1) {
			killed_within(script, number);
		} else if (!too_long && sscanf(line, "exit %9d", &number) == 1) {
			return OCRE_W_EXITCODE(number, 0);
		} else {
			print(script->stderr_fd, "Invalid command\n");
			return OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT);
		}
	}

	return ferror(script->image) ? OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT) : OCRE_W_EXITCODE(0, 0);
}

static int script_thread_execute(void *runtime_context, sem_t *sem)
{
	struct script *script = runtime_context;

	pthread_mutex_lock(&script->mutex);
	script->running = true;
	script->killed = false;
	pthread_mutex_unlock(&script->mutex);

	/* From now on, it can be killed. ocre_container_start() waits for this. */

	sem_post(sem);

	int status = run(script);

	/* If kill() was successful, the exit status must say so, even if the script has just ended */

	pthread_mutex_lock(&script->mutex);
	script->running = false;
	if (script->killed) {
		status = OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL);
	}
	pthread_mutex_unlock(&script->mutex);

	return status;
}

static int script_kill(void *runtime_context)
{
	struct script *script = runtime_context;
	int ret = -1;

	pthread_mutex_lock(&script->mutex);

	/* It can be called just before the script starts, or just after it ends */

	if (script->running) {
		script->killed = true;
		pthread_cond_signal(&script->cond);
		ret = 0;
	}

	pthread_mutex_unlock(&script->mutex);

	return ret;
}

static bool init_cond(pthread_cond_t *cond)
{
	pthread_condattr_t attr;

	if (pthread_condattr_init(&attr)) {
		return false;
	}

	/* Otherwise, changing the date would change how long the scripts sleep */

	bool ok = !pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) && !pthread_cond_init(cond, &attr);

	pthread_condattr_destroy(&attr);

	return ok;
}

static void *script_create(const char *container_id, const char *img_path, const char *workdir,
			   const char *context_workdir, const char **capabilities, const char **argv, const char **envp,
			   const char **mounts, const char **devices, void *shared_heap, size_t shared_heap_size,
			   int stdin_fd, int stdout_fd, int stderr_fd)
{
	/* The scripts have no use for the arguments, the environment and the input, so these are ignored. But whoever
	 * asks for a capability, a mount or a device expects the container to have it.
	 *
	 * context_workdir is only for what connects the containers of a context. A runtime engine that supports the
	 * virtual files of Ocre gives it to ocre_vfs_create().
	 */

	if ((capabilities && *capabilities) || (mounts && *mounts) || (devices && *devices)) {
		fprintf(stderr, "Scripts do not support capabilities, mounts and devices\n");
		return NULL;
	}

	struct script *script = calloc(1, sizeof(struct script));
	if (!script) {
		return NULL;
	}

	script->stdout_fd = stdout_fd;
	script->stderr_fd = stderr_fd;

	/* Ocre does not check if the image exists, and the path is not valid after we return */

	script->image = fopen(img_path, "r");
	if (!script->image) {
		perror(img_path);
		goto error_script;
	}

	if (pthread_mutex_init(&script->mutex, NULL)) {
		goto error_image;
	}

	if (!init_cond(&script->cond)) {
		goto error_mutex;
	}

	return script;

error_mutex:
	pthread_mutex_destroy(&script->mutex);

error_image:
	fclose(script->image);

error_script:
	free(script);

	return NULL;
}

static int script_destroy(void *runtime_context)
{
	struct script *script = runtime_context;

	pthread_cond_destroy(&script->cond);
	pthread_mutex_destroy(&script->mutex);
	fclose(script->image);
	free(script);

	return 0;
}

/* There is nothing to do in init() and deinit(), and the scripts cannot be stopped or paused */

const struct ocre_runtime_vtable ocre_sample_script_vtable = {
	.runtime_name = "sample/script",
	.create = script_create,
	.destroy = script_destroy,
	.thread_execute = script_thread_execute,
	.kill = script_kill,
};
