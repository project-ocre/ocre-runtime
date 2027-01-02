/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The firmware of the boards has the real one too. There, the linker replaces it: check unit_tests.py. */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define ocre_wamr_vtable __wrap_ocre_wamr_vtable
#endif

#include <ocre/error.h>
#include <ocre/runtime/wamr/wasip1.h>

#include "../../../src/vfs/vfs_container.h"
#include "fake_runtime.h"

#ifdef OCRE_TEST_BOARD_DIRECTORY
/* Nobody needs this one. But without it, GNU ld 2.42 crashes when it links the simulator of NuttX with "-r": each
 * function or variable that it replaces needs somebody who uses the real one.
 */
extern const struct ocre_runtime_vtable __real_ocre_wamr_vtable;
const struct ocre_runtime_vtable *const fake_replaced_vtable = &__real_ocre_wamr_vtable;
#endif

struct fake_runtime fake = {
	.mutex = PTHREAD_MUTEX_INITIALIZER,
	.cond = PTHREAD_COND_INITIALIZER,
};

/* Memory allocations can fail on purpose in the code under test, so only fake_runtime_reset() allocates memory */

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

/* A container that is still running uses its memory. This is only possible after a test that failed. */
static void forget_containers(void)
{
	bool used = false;

	for (int i = 0; i < fake.count; i++) {
		used |= fake.containers[i].executing;
	}

	if (!used) {
		free(fake.containers);
	}

	fake.containers = NULL;
	fake.count = 0;
}

void fake_runtime_reset(void)
{
	pthread_mutex_lock(&fake.mutex);

	fake.create_fails = false;
	fake.create_error = NULL;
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
	fake.misuse = NULL;

	forget_containers();
	fake.containers = calloc(FAKE_CONTAINERS, sizeof(*fake.containers));

	unlock();
}

void fake_runtime_let_end(void)
{
	pthread_mutex_lock(&fake.mutex);
	fake.never_ready = false;
	fake.ignores_kill = false;
	fake.stop_result = 0;
	fake.kill_result = 0;
	fake.unpause_result = 0;
	unlock();
}

void fake_runtime_reuse(void)
{
	pthread_mutex_lock(&fake.mutex);

	for (int i = 0; i < fake.count; i++) {
		if (!fake.containers[i].destroyed) {
			misuse("fake_runtime_reuse() was called while there was a container");
		}
	}

	memset(fake.containers, 0, fake.count * sizeof(*fake.containers));
	fake.count = 0;
	unlock();
}

void fake_runtime_free(void)
{
	pthread_mutex_lock(&fake.mutex);
	forget_containers();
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

/* As the real one does it */
static bool has_right_files(const struct ocre_runtime_create_args *args)
{
	if (!fake.checks_files || !args->check_files) {
		return true;
	}

	struct ocre_vfs *vfs = ocre_vfs_create_with_image((const char *const *)args->devices, args->image_files,
							  args->context_workdir, NULL, args->error);
	const bool right = vfs && !args->check_files(args->check_files_arg, vfs);

	if (vfs) {
		ocre_vfs_destroy(vfs);
	}

	return right;
}

static void *create(const struct ocre_runtime_vtable *runtime, const struct ocre_runtime_create_args *args)
{
	if (!has_right_files(args)) {
		return NULL;
	}

	pthread_mutex_lock(&fake.mutex);

	if (!fake.containers || fake.count == FAKE_CONTAINERS) {
		/* Otherwise this would look like the failure that some tests ask for */

		misuse("The test needs more containers than the fake has");
	}

	if (fake.create_fails || !fake.containers || fake.count == FAKE_CONTAINERS) {
		if (fake.create_error) {
			ocre_error_set(args->error, OCRE_ERROR_NOT_FOUND, "%s", fake.create_error);
		}

		unlock();
		return NULL;
	}

	struct fake_container *container = &fake.containers[fake.count++];

	container->runtime = runtime;
	snprintf(container->id, sizeof(container->id), "%s", args->container_id);
	snprintf(container->image_path, sizeof(container->image_path), "%s", args->img_path);
	snprintf(container->program, sizeof(container->program), "%s", args->program);
	container->image_offset = args->img_offset;
	container->image_size = args->img_size;
	snprintf(container->context_workdir, sizeof(container->context_workdir), "%s", args->context_workdir);
	join(container->capabilities, sizeof(container->capabilities), args->capabilities);
	join(container->devices, sizeof(container->devices), args->devices);
	container->argv = args->argv;
	container->envp = args->envp;
	container->shared_heap = args->shared_heap;
	container->shared_heap_size = args->shared_heap_size;
	container->fds[0] = -1;
	container->fds[1] = args->stdout_fd;
	container->fds[2] = args->stderr_fd;

	unlock();

	return container;
}

static void *fake_create(const struct ocre_runtime_create_args *args)
{
	if (fake.init_count != fake.deinit_count + 1) {
		misuse("create() was called without init()");
	}

	return create(&ocre_wamr_vtable, args);
}

static void *fake_minimal_create(const struct ocre_runtime_create_args *args)
{
	return create(&fake_minimal_vtable, args);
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

static int fake_thread_execute(void *runtime_context, int stdin_fd, sem_t *sem)
{
	struct fake_container *container = lock(runtime_context);

	if (container->executing) {
		misuse("thread_execute() was called while the container was running");
	}

	container->executing = true;
	container->ready = false;
	container->is_paused = false;
	container->fds[0] = stdin_fd;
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

static const char *const platforms[] = {"wasip1/wasm/lime1", "wasip1/wasm", NULL};

const struct ocre_runtime_vtable ocre_wamr_vtable = {
	.runtime_name = "wamr/wasip1",
	.platforms = platforms,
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
