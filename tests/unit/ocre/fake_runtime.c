/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <ocre/runtime/wamr/wasip1.h>

#include "fake_runtime.h"

struct fake_runtime fake = {
	.mutex = PTHREAD_MUTEX_INITIALIZER,
	.cond = PTHREAD_COND_INITIALIZER,
};

/* Memory allocations can fail on purpose in the code under test, so do not allocate any memory here */

static void misuse(const char *what)
{
	if (!fake.misuse) {
		fake.misuse = what;
	}
}

static struct fake_container *lock(void *runtime_context)
{
	struct fake_container *container = runtime_context;

	pthread_mutex_lock(&fake.mutex);

	if (container->destroyed) {
		misuse("Container was used after destroy()");
	}

	return container;
}

static void unlock(void)
{
	pthread_cond_broadcast(&fake.cond);
	pthread_mutex_unlock(&fake.mutex);
}

void fake_runtime_reset(void)
{
	pthread_mutex_lock(&fake.mutex);

	fake.create_fails = false;
	fake.exit_at_once = false;
	fake.never_ready = false;
	fake.ignores_kill = false;
	fake.exit_code = 0;
	fake.init_result = 0;
	fake.deinit_result = 0;
	fake.stop_result = 0;
	fake.kill_result = 0;
	fake.pause_result = 0;
	fake.unpause_result = 0;
	fake.init_count = 0;
	fake.deinit_count = 0;
	fake.count = 0;
	fake.misuse = NULL;

	memset(fake.containers, 0, sizeof(fake.containers));

	unlock();
}

struct fake_container *fake_last(void)
{
	return fake.count ? &fake.containers[fake.count - 1] : NULL;
}

void fake_exit(struct fake_container *container, int exit_code)
{
	pthread_mutex_lock(&fake.mutex);
	container->exit_requested = true;
	container->exit_code = exit_code;
	unlock();
}

void fake_set_ready(void)
{
	pthread_mutex_lock(&fake.mutex);
	fake.never_ready = false;
	unlock();
}

void fake_wait_executing(struct fake_container *container, int n)
{
	pthread_mutex_lock(&fake.mutex);
	while (container->executed < n) {
		pthread_cond_wait(&fake.cond, &fake.mutex);
	}
	unlock();
}

static int fake_init(void)
{
	pthread_mutex_lock(&fake.mutex);

	if (fake.init_count != fake.deinit_count) {
		misuse("init() was called twice");
	}

	fake.init_count++;
	unlock();

	return fake.init_result;
}

static int fake_deinit(void)
{
	pthread_mutex_lock(&fake.mutex);

	fake.deinit_count++;

	if (fake.init_count != fake.deinit_count) {
		misuse("deinit() was called without init()");
	}

	for (int i = 0; i < fake.count; i++) {
		if (!fake.containers[i].destroyed) {
			misuse("deinit() was called before all containers were destroyed");
		}
	}

	unlock();

	return fake.deinit_result;
}

static void join(char *out, size_t size, const char **strings)
{
	size_t len = 0;

	for (size_t i = 0; strings && strings[i]; i++) {
		len += snprintf(out + len, size - len, "%s%s", i ? " " : "", strings[i]);
	}
}

static void *create(const struct ocre_runtime_vtable *runtime, const char *container_id, const char *img_path,
		    const char *context_workdir, const char **capabilities, const char **argv, const char **envp,
		    const char **devices, void *shared_heap, size_t shared_heap_size, int stdin_fd, int stdout_fd,
		    int stderr_fd)
{
	pthread_mutex_lock(&fake.mutex);

	if (fake.count == FAKE_CONTAINERS) {
		/* Otherwise this would look like the failure that some tests ask for */

		misuse("The test needs more containers than the fake has");
	}

	if (fake.create_fails || fake.count == FAKE_CONTAINERS) {
		unlock();
		return NULL;
	}

	struct fake_container *container = &fake.containers[fake.count++];

	container->runtime = runtime;
	snprintf(container->id, sizeof(container->id), "%s", container_id);
	snprintf(container->image_path, sizeof(container->image_path), "%s", img_path);
	snprintf(container->context_workdir, sizeof(container->context_workdir), "%s", context_workdir);
	join(container->capabilities, sizeof(container->capabilities), capabilities);
	join(container->devices, sizeof(container->devices), devices);
	container->argv = argv;
	container->envp = envp;
	container->shared_heap = shared_heap;
	container->shared_heap_size = shared_heap_size;
	container->fds[0] = stdin_fd;
	container->fds[1] = stdout_fd;
	container->fds[2] = stderr_fd;

	unlock();

	return container;
}

static void *fake_create(const char *container_id, const char *img_path, const char *context_workdir,
			 const char **capabilities, const char **argv, const char **envp, const char **devices,
			 void *shared_heap, size_t shared_heap_size, int stdin_fd, int stdout_fd, int stderr_fd)
{
	if (fake.init_count != fake.deinit_count + 1) {
		misuse("create() was called without init()");
	}

	return create(&ocre_wamr_vtable, container_id, img_path, context_workdir, capabilities, argv, envp, devices,
		      shared_heap, shared_heap_size, stdin_fd, stdout_fd, stderr_fd);
}

static void *fake_minimal_create(const char *container_id, const char *img_path, const char *context_workdir,
				 const char **capabilities, const char **argv, const char **envp, const char **devices,
				 void *shared_heap, size_t shared_heap_size, int stdin_fd, int stdout_fd, int stderr_fd)
{
	return create(&fake_minimal_vtable, container_id, img_path, context_workdir, capabilities, argv, envp, devices,
		      shared_heap, shared_heap_size, stdin_fd, stdout_fd, stderr_fd);
}

static int fake_destroy(void *runtime_context)
{
	struct fake_container *container = lock(runtime_context);

	if (container->executing) {
		misuse("destroy() was called while the container was running or paused");
	}

	container->destroyed++;
	unlock();

	return 0;
}

static int fake_thread_execute(void *runtime_context, sem_t *sem)
{
	struct fake_container *container = lock(runtime_context);

	if (container->executing) {
		misuse("thread_execute() was called while the container was running");
	}

	container->executing = true;
	container->ready = false;
	container->is_paused = false;
	container->executed++;
	pthread_cond_broadcast(&fake.cond);

	while (fake.never_ready) {
		pthread_cond_wait(&fake.cond, &fake.mutex);
	}

	sem_post(sem);
	container->ready = true;

	if (fake.exit_at_once) {
		container->exit_code = fake.exit_code;
	} else {
		while (!container->exit_requested) {
			pthread_cond_wait(&fake.cond, &fake.mutex);
		}
	}

	int exit_code = container->exit_code;

	/* It can be started again */

	container->exit_requested = false;
	container->executing = false;

	unlock();

	return exit_code;
}

/* The other functions are only for a container that is ready. It can also have just ended. */
static struct fake_container *lock_ready(void *runtime_context, const char *what)
{
	struct fake_container *container = lock(runtime_context);

	if (!container->ready) {
		misuse(what);
	}

	return container;
}

static int fake_stop(void *runtime_context)
{
	struct fake_container *container = lock_ready(runtime_context, "stop() was called before the semaphore");
	container->stopped++;
	unlock();

	return fake.stop_result;
}

static int fake_kill(void *runtime_context)
{
	struct fake_container *container = lock_ready(runtime_context, "kill() was called before the semaphore");

	container->killed++;

	if (!fake.kill_result && !fake.ignores_kill && container->executing) {
		container->exit_requested = true;
		container->exit_code = fake.exit_code;
	}

	unlock();

	return fake.kill_result;
}

static int fake_pause(void *runtime_context)
{
	struct fake_container *container = lock_ready(runtime_context, "pause() was called before the semaphore");

	if (container->is_paused) {
		misuse("pause() was called for a paused container");
	}

	container->paused++;
	container->is_paused = !fake.pause_result;
	unlock();

	return fake.pause_result;
}

static int fake_unpause(void *runtime_context)
{
	struct fake_container *container = lock(runtime_context);

	if (!container->is_paused) {
		misuse("unpause() was called for a container that is not paused");
	}

	container->unpaused++;
	container->is_paused = container->is_paused && fake.unpause_result;

	if (!container->stopped && !container->killed) {
		container->unpaused_before_request++;
	}

	unlock();

	return fake.unpause_result;
}

/* This replaces the one of WAMR, which is always registered by ocre_initialize() */

const struct ocre_runtime_vtable ocre_wamr_vtable = {
	.runtime_name = "wamr/wasip1",
	.init = fake_init,
	.deinit = fake_deinit,
	.create = fake_create,
	.destroy = fake_destroy,
	.thread_execute = fake_thread_execute,
	.stop = fake_stop,
	.kill = fake_kill,
	.pause = fake_pause,
	.unpause = fake_unpause,
};

const struct ocre_runtime_vtable fake_minimal_vtable = {
	.runtime_name = "fake/minimal",
	.create = fake_minimal_create,
	.destroy = fake_destroy,
	.thread_execute = fake_thread_execute,
	.kill = fake_kill,
};
