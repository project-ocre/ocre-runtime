/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Containers that survive a reset, with CONFIG_OCRE_KEEP_CONTAINERS */

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "container.h"
#include "container_store.h"
#include "util/rm_rf.h"

#include "capture.h"
#include "error_check.h"
#include "ocre_fixture.h"
#include "thread_value.h"

#define LIST(...) ((const char *[]){__VA_ARGS__, NULL})

static bool fail_fsync;
static int syncs;

int __real_fsync(int fd);

int __wrap_fsync(int fd)
{
	syncs++;

	if (fail_fsync) {
		errno = ENOSPC;
		return -1;
	}

	return __real_fsync(fd);
}

/* The thread that stops a container only gets the mutex back when this is posted */
static sem_t wake_up;
static thread_value late;

int __real_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);

int __wrap_pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
	const int rc = __real_pthread_cond_wait(cond, mutex);

	if (thread_value_get(&late)) {
		thread_value_set(&late, 0);
		pthread_mutex_unlock(mutex);
		sem_wait(&wake_up);
		pthread_mutex_lock(mutex);
	}

	return rc;
}

/* A container only starts again when the test allows it, also if the computer is slow */
static atomic_bool hold_restarts;

int __real_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline);

int __wrap_pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline)
{
	struct timespec soon;

	if (!hold_restarts) {
		return __real_pthread_cond_timedwait(cond, mutex, deadline);
	}

	clock_gettime(CLOCK_MONOTONIC, &soon);
	soon.tv_nsec += 1000000;
	soon.tv_sec += soon.tv_nsec / 1000000000;
	soon.tv_nsec %= 1000000000;

	/* As if it had returned without a reason, which POSIX allows. Then the caller waits again. */

	const int rc = __real_pthread_cond_timedwait(cond, mutex, &soon);

	return rc == ETIMEDOUT ? 0 : rc;
}

/* The program ends, and the container waits for its next start */
static void exit_and_wait(struct ocre_container *container, struct fake_container *f)
{
	hold_restarts = true;
	fake_exit(f, 0);

	while (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_EXITED) {
		usleep(1000);
	}
}

static int late_kill_worker(void *container)
{
	thread_value_set(&late, 1);

	return ocre_container_kill(container, NULL);
}

void setUp(void)
{
	fail_fsync = false;
	hold_restarts = false;
	ocre_fixture_set_up();
}

void tearDown(void)
{
	ocre_fixture_tear_down();
}

/* Close the context in an orderly way, and open it again */
static void reopen(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
	fake_runtime_reuse();
	context = ocre_create_context(tmp_dir, NULL);
	TEST_ASSERT_NOT_NULL(context);
}

/* What the next start of the device finds if the power is lost now. This is another context, so the containers of the
 * first one do not notice it.
 */
static struct ocre_context *lose_power(void)
{
	char copy[80];

	snprintf(copy, sizeof(copy), "%s/after", tmp_dir);

	if (tmp_exists("after")) {
		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(copy));
	}

	tmp_mkdir("after");
	tmp_copy("images", "after/images");
	tmp_copy("containers", "after/containers");

	struct ocre_context *after = ocre_create_context(copy, NULL);
	TEST_ASSERT_NOT_NULL(after);

	return after;
}

/* Everything that changes if somebody writes to the directories of the containers. Some file systems of the boards do
 * not know when a file was changed. But what has to survive is also synced.
 */
static void add_to_snapshot(char *snapshot, size_t size, const char *name)
{
	struct stat st;
	char path[200];
	const struct dirent *entry;

	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path(name), &st));

	/* On Zephyr, the size of a directory is a random number */

	snprintf(snapshot + strlen(snapshot), size - strlen(snapshot), "%s %lu %lu %ld.%ld %ld.%ld\n", name,
		 (unsigned long)st.st_ino, S_ISDIR(st.st_mode) ? 0 : (unsigned long)st.st_size, (long)st.st_mtim.tv_sec,
		 (long)st.st_mtim.tv_nsec, (long)st.st_ctim.tv_sec, (long)st.st_ctim.tv_nsec);
	TEST_ASSERT_LESS_THAN_size_t(size - 1, strlen(snapshot));

	if (!S_ISDIR(st.st_mode)) {
		return;
	}

	DIR *directory = opendir(tmp_path(name));

	TEST_ASSERT_NOT_NULL(directory);

	while ((entry = readdir(directory))) {
		if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
			snprintf(path, sizeof(path), "%s/%s", name, entry->d_name);
			add_to_snapshot(snapshot, size, path);
		}
	}

	closedir(directory);
}

static void take_snapshot(char *snapshot, size_t size)
{
	snprintf(snapshot, size, "%d\n", syncs);
	add_to_snapshot(snapshot, size, "containers");
}

static struct ocre_container *create_with_policy(const char *id, const char *policy)
{
	const struct ocre_container_args args = {.restart = policy};
	struct ocre_container *container = ocre_context_create_container(context, "image.wasm", id, true, &args, NULL);

	TEST_ASSERT_NOT_NULL(container);

	return container;
}

/* The fake of the newest container with this ID. After the context was opened again, there is more than one. */
static struct fake_container *get_fake(const char *id)
{
	for (int i = fake.count - 1; i >= 0; i--) {
		if (!strcmp(fake.containers[i].id, id)) {
			return &fake.containers[i];
		}
	}

	TEST_FAIL_MESSAGE(id);

	return NULL;
}

static struct ocre_container *get(struct ocre_context *from, const char *id)
{
	struct ocre_container *container = ocre_context_get_container_by_id(from, id, NULL);

	TEST_ASSERT_NOT_NULL_MESSAGE(container, id);

	return container;
}

static void test_settings(void)
{
	const struct ocre_container_args args = {
		.runtime = "fake/minimal",
		.entrypoint = "image.wasm",
		.argv = LIST("a", "", "two\nlines"),
		.envp = LIST("A=B"),
		.capabilities = LIST("filesystem", "networking"),
		.mounts = LIST("data:/data"),
		.devices = LIST("/dev/null=null"),
	};

	store_image(tmp_dir, "other.wasm", NULL);
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "other.wasm", "c", false, &args, NULL));
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "image.wasm", NULL, true, NULL, NULL));
	tmp_write("containers/c/rootfs/file", "", 0);

	/* The input is only different in the firmware, so look at what is saved */

	for (int i = 0; i < 2; i++) {
		struct ocre_container_config config;
		const struct ocre_container_args interactive = {.interactive = i};

		TEST_ASSERT_NOT_NULL(
			ocre_context_create_container(context, "image.wasm", "i", true, &interactive, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_store_read_config(tmp_path("containers/i"), &config));
		TEST_ASSERT_EQUAL(i, config.interactive);
		ocre_container_config_clear(&config);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, get(context, "i"), NULL));
	}

	for (int i = 0; i < 2; i++) {
		char devices[512];

		reopen();
		TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));

		struct ocre_container *container = get(context, "c");
		ASSERT_STATUS(CREATED, container);
		TEST_ASSERT_FALSE(ocre_container_is_detached(container));
		TEST_ASSERT_EQUAL_STRING("other.wasm", ocre_container_get_image(container));

		const struct fake_container *f = get_fake("c");

		TEST_ASSERT_EQUAL_PTR(&fake_minimal_vtable, f->runtime);
		TEST_ASSERT_EQUAL_STRING(stored_program("other.wasm"), f->image_path);
		TEST_ASSERT_EQUAL_STRING("image.wasm", f->program);
		TEST_ASSERT_EQUAL_STRING_ARRAY(args.argv, f->argv, 3);
		TEST_ASSERT_NULL(f->argv[3]);
		TEST_ASSERT_EQUAL_STRING("A=B", f->envp[0]);
		TEST_ASSERT_EQUAL_STRING("filesystem networking", f->capabilities);
		snprintf(devices, sizeof(devices), "/=bind,src=%s /data=bind,src=%s /dev/null=null",
			 tmp_path("containers/c/rootfs"), tmp_path("volumes/data"));
		TEST_ASSERT_EQUAL_STRING(devices, f->devices);
		TEST_ASSERT_TRUE(tmp_exists("containers/c/rootfs/file"));

		/* It is still used */

		TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_volume(context, "data", NULL));
		TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_image(context, "other.wasm", NULL));
		TEST_ASSERT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, NULL, NULL));
	}

	/* Until the user removes it */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, get(context, "c"), NULL));
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
	reopen();
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
}

static void test_automatic_removal_is_not_saved(void)
{
	for (int i = 0; i < 2; i++) {
		const struct ocre_container_args args = {
			.capabilities = i ? LIST("filesystem") : NULL,
			.auto_remove = true,
		};

		TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL));
		TEST_ASSERT_EQUAL(i == 1, tmp_exists("containers/c"));
		TEST_ASSERT_FALSE(tmp_exists("containers/c/config"));

		struct ocre_context *after = lose_power();
		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(after));
		TEST_ASSERT_FALSE(tmp_exists("after/containers/c"));
		TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(after));

		reopen();
		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	}
}

/* Which containers start, for the policies from first to last */
static void check_start_at_boot(int first, int last)
{
	static const char *const policies[] = {NULL, "no", "on-failure", "always", "unless-stopped"};
	static const char *const states[] = {"created", "running", "stopped", "killed", "finished"};
	static const bool expected[5][5] = {
		[3] = {false, true, true, true, true},
		[4] = {false, true, false, false, true},
	};
	char id[8];

	for (int p = first; p <= last; p++) {
		for (int s = 0; s < 5; s++) {
			snprintf(id, sizeof(id), "c%d%d", p, s);

			struct ocre_container *container = create_with_policy(id, policies[p]);
			struct fake_container *f = fake_last();

			if (s) {
				TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
			}

			if (s == 2) {
				TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(container, NULL));
				finish_container(container, f);
			} else if (s == 3) {
				TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
				ASSERT_EXIT_CODE(0, container);
			} else if (s == 4) {
				fake_exit(f, 1);
				ASSERT_EXIT_CODE(1, container);
			}
		}
	}

	/* A loss of power, a normal end, and the same again, because an automatic start does not change anything */

	for (int i = 0; i < 3; i++) {
		struct ocre_context *now = i ? context : lose_power();

		TEST_ASSERT_EQUAL_INT(5 * (last - first + 1), ocre_context_get_container_count(now));

		for (int n = 0; n < 2; n++) {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(now));

			for (int p = first; p <= last; p++) {
				for (int s = 0; s < 5; s++) {
					snprintf(id, sizeof(id), "c%d%d", p, s);
					TEST_ASSERT_EQUAL_INT_MESSAGE(expected[p][s] ? OCRE_CONTAINER_STATUS_RUNNING
										     : OCRE_CONTAINER_STATUS_CREATED,
								      ocre_container_get_status(get(now, id)),
								      states[s]);
				}
			}
		}

		if (!i) {
			TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(now));
		}

		reopen();
	}

	for (int p = first; p <= last; p++) {
		for (int s = 0; s < 5; s++) {
			snprintf(id, sizeof(id), "c%d%d", p, s);
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, get(context, id), NULL));
		}
	}

	reopen();
}

static void test_start_at_boot(void)
{
#ifdef OCRE_TEST_BOARD_DIRECTORY
	/* There is not enough memory for all of them at the same time */

	for (int p = 0; p < 5; p++) {
		check_start_at_boot(p, p);
	}
#else
	check_start_at_boot(0, 4);
#endif
}

/* The last thing that the user wants is what counts */
static void test_user_changes_it(void)
{
	create_with_policy("c", "unless-stopped");

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "c"), NULL));
		reopen();
		TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
		ASSERT_STATUS(RUNNING, get(context, "c"));

		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(get(context, "c"), NULL));
		ASSERT_EXIT_CODE(0, get(context, "c"));
		reopen();
		TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
		ASSERT_STATUS(CREATED, get(context, "c"));
	}

	/* The user can be faster than the application */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "c"), NULL));
	reopen();
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "c"), NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
	TEST_ASSERT_EQUAL_INT(1, fake_last()->executed);

	/* It waits to start again, and the user does not want this */

	exit_and_wait(get(context, "c"), fake_last());
	TEST_ASSERT_TRUE(tmp_exists("containers/c/restart"));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_stop(get(context, "c"), NULL));
	TEST_ASSERT_FALSE(tmp_exists("containers/c/restart"));
}

/* The flash is only written if the user does something that changes what is saved */
static void test_writes(void)
{
	static char before[1500], after[1500];
	static const char *const policies[] = {"no", "on-failure", "always", "unless-stopped"};

	for (int i = 0; i < 4; i++) {
		struct ocre_container *container = create_with_policy(policies[i], policies[i]);
		struct fake_container *f = fake_last();

		take_snapshot(before, sizeof(before));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		take_snapshot(after, sizeof(after));
		TEST_ASSERT_EQUAL_MESSAGE(i < 2, !strcmp(before, after), policies[i]);

		/* It fails, and starts again if this is in the policy */

		fake_exit(f, 1);
		if (i) {
			fake_wait_executing(f, 2);
			fake_exit(f, 1);
			fake_wait_executing(f, 3);
		} else {
			ASSERT_EXIT_CODE(1, container);
			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_unpause(container, NULL));

		take_snapshot(before, sizeof(before));
		TEST_ASSERT_EQUAL_STRING(after, before);

		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
		ASSERT_EXIT_CODE(0, container);
		take_snapshot(after, sizeof(after));
		TEST_ASSERT_EQUAL_MESSAGE(i < 3, !strcmp(before, after), policies[i]);

		/* The user has already wanted this before */

		if (i == 2) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
			take_snapshot(before, sizeof(before));
			TEST_ASSERT_EQUAL_STRING(after, before);
		}
	}

	/* The end, the next start, and one that removes itself */

	take_snapshot(before, sizeof(before));
	reopen();
	TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_stop_containers(context, 0));

	struct ocre_container *container = ocre_context_create_container(
		context, "image.wasm", "rm", false, &(const struct ocre_container_args){.auto_remove = true}, NULL);
	fake.exit_at_once = true;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	take_snapshot(after, sizeof(after));
	TEST_ASSERT_EQUAL_STRING(before, after);
}

static int stop_worker(void *timeout_ms)
{
	return ocre_context_stop_containers(context, *(int *)timeout_ms);
}

/* They can finish their work, and start again after the reset */
static void test_stop_containers(void)
{
	int timeout_ms = 60000;
	struct worker worker = {0};

	struct ocre_container *running = create_with_policy("running", "unless-stopped");
	struct fake_container *f = fake_last();
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(running, NULL));

	struct ocre_container *paused = start_container("paused");
	struct fake_container *f_paused = fake_last();
	TEST_ASSERT_EQUAL_INT(0, ocre_container_pause(paused, NULL));

	struct ocre_container *waiting = create_with_policy("waiting", "unless-stopped");
	struct fake_container *f_waiting = fake_last();
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(waiting, NULL));
	exit_and_wait(waiting, f_waiting);

	create_container("created");

	worker_start(&worker, stop_worker, &timeout_ms);
	while (!f_paused->stopped) {
		usleep(1000);
	}

	/* It waits for them */

	usleep(200000);
	TEST_ASSERT_FALSE(__atomic_load_n(&worker.finished, __ATOMIC_SEQ_CST));
	fake_exit(f, 0);
	fake_exit(f_paused, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	TEST_ASSERT_EQUAL_INT(1, f->stopped);
	TEST_ASSERT_EQUAL_INT(0, f->killed);
	ASSERT_STATUS(STOPPED, running);
	ASSERT_STATUS(STOPPED, paused);
	ASSERT_STATUS(STOPPED, waiting);
	ASSERT_STATUS(CREATED, get(context, "created"));

	/* Also not when it is time for this */

	hold_restarts = false;

	const int executed = f_waiting->executed;
	usleep(300000);
	TEST_ASSERT_EQUAL_INT(executed, f_waiting->executed);

	reopen();
	TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
	ASSERT_STATUS(RUNNING, get(context, "running"));
	ASSERT_STATUS(RUNNING, get(context, "waiting"));
	ASSERT_STATUS(CREATED, get(context, "paused"));

	/* These do not end. So they are killed, and this is also not what the user wants. */

	timeout_ms = 100;
	TEST_ASSERT_EQUAL_INT(0, ocre_context_stop_containers(context, timeout_ms));
	ASSERT_STATUS(STOPPED, get(context, "running"));
	f = get_fake("running");
	TEST_ASSERT_EQUAL_INT(1, f->stopped);
	TEST_ASSERT_GREATER_THAN_INT(0, f->killed);

	/* The context still works, and remembers what the user does */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "running"), NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(get(context, "running"), NULL));
	ASSERT_EXIT_CODE(0, get(context, "running"));
	TEST_ASSERT_FALSE(tmp_exists("containers/running/restart"));
	TEST_ASSERT_TRUE(tmp_exists("containers/waiting/restart"));
}

/* The user sees the errors, and it is normal that not all the containers run */
static void test_end_without_errors(void)
{
	create_container("created");

	struct ocre_container *stopped = start_container("stopped");
	fake_exit(fake_last(), 0);
	ASSERT_EXIT_CODE(0, stopped);

	struct ocre_container *waiting = create_with_policy("waiting", "always");
	struct fake_container *f_waiting = fake_last();
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(waiting, NULL));
	exit_and_wait(waiting, f_waiting);

	start_container("running");

	capture_start();
	const int stop_result = ocre_context_stop_containers(context, 0);
	const int destroy_result = ocre_destroy_context(context);
	capture_stop();

	context = ocre_create_context(tmp_dir, NULL);
	TEST_ASSERT_NOT_NULL(context);

	TEST_ASSERT_EQUAL_INT(0, stop_result);
	TEST_ASSERT_EQUAL_INT(0, destroy_result);
	TEST_ASSERT_NULL_MESSAGE(strstr(captured_stderr, "<err>"), captured_stderr);
}

/* Somebody kills a container that waits for its next start, and somebody else removes it at the same time */
static void test_remove_during_kill(void)
{
	struct ocre_container *container = create_with_policy("c", "unless-stopped");
	struct worker killer;

	TEST_ASSERT_EQUAL_INT(0, sem_init(&wake_up, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	exit_and_wait(container, fake_last());

	ocre_container_hold(container);
	worker_start(&killer, late_kill_worker, container);
	TEST_ASSERT_TRUE(worker_wait_blocked(&killer));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* Another container could already have the same name */

	create_with_policy("c", "unless-stopped");
	tmp_write("containers/c/restart", "", 0);

	sem_post(&wake_up);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&killer));
	TEST_ASSERT_TRUE(tmp_exists("containers/c/restart"));

	ocre_container_release(container);
	sem_destroy(&wake_up);
}

/* Somebody stops it while it waits for its next start, and somebody else starts it. The start was the last one, so it
 * also counts after a reset.
 */
static void test_stop_and_start_at_the_same_time(void)
{
	struct worker killer;
	struct ocre_container *container = create_with_policy("c", "unless-stopped");

	TEST_ASSERT_EQUAL_INT(0, sem_init(&wake_up, 0, 0));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	exit_and_wait(container, fake_last());

	worker_start(&killer, late_kill_worker, container);
	TEST_ASSERT_TRUE(worker_wait_blocked(&killer));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	sem_post(&wake_up);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&killer));

	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_TRUE(tmp_exists("containers/c/restart"));
	sem_destroy(&wake_up);
}

/* The device has just started, and the user is faster than the application */
static void test_stop_before_the_start_at_boot(void)
{
	static const char *const policies[] = {"unless-stopped", "always"};

	for (int i = 0; i < 2; i++) {
		struct ocre_error error;
		struct ocre_container *container = create_with_policy("c", policies[i]);

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		reopen();
		container = get(context, "c");
		ASSERT_STATUS(CREATED, container);
		TEST_ASSERT_EQUAL_INT(0, i ? ocre_container_kill_and_wait(container, -1, NULL)
					   : ocre_container_stop_and_wait(container, 1000, -1, NULL));
		ASSERT_STATUS(STOPPED, container);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
		ASSERT_STATUS(STOPPED, container);
		ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running", ocre_container_stop(container, &error));

		/* What the policy says about the next one does not change */

		reopen();
		TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
		TEST_ASSERT_EQUAL_INT(i ? OCRE_CONTAINER_STATUS_RUNNING : OCRE_CONTAINER_STATUS_CREATED,
				      ocre_container_get_status(get(context, "c")));

		if (!i) {
			/* It does not start by itself, so there is nothing to stop */

			ASSERT_FAILS(NOT_RUNNING, "Container 'c' is not running",
				     ocre_container_stop(get(context, "c"), &error));
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, get(context, "c"), NULL));
		}
	}
}

static void test_failed_writes(void)
{
	/* There is no space for a new container */

	fail_fsync = true;
	TEST_ASSERT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, NULL, NULL));
	fail_fsync = false;
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	struct ocre_container *container = create_with_policy("c", "unless-stopped");

	/* If this cannot be saved, the container does not run */

	TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("containers/c"), tmp_path("hidden")));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_STATUS(CREATED, container);
	TEST_ASSERT_EQUAL_INT(0, fake_last()->executed);
	TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("hidden"), tmp_path("containers/c")));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* The user has to know that it is going to start again */

	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("containers/c/restart")));
	tmp_mkdir("containers/c/restart");
	tmp_write("containers/c/restart/file", "x", 1); /* On Zephyr, unlink() removes an empty directory */
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	ASSERT_EXIT_CODE(0, container);
}

/* If it could not start, it also does not start after a reset */
static void test_failed_start(void)
{
	bool failed = true;

	for (int i = 1; failed; i++) {
		struct ocre_container *container = create_with_policy("c", "always");

		fail_alloc_start(i);
		const int rc = ocre_container_start(container, NULL);
		failed = fail_alloc_stop();

		TEST_ASSERT_EQUAL(!rc, tmp_exists("containers/c/restart"));
		TEST_ASSERT_EQUAL(!rc, fake_last()->executed == 1);

		if (!rc) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
			ASSERT_EXIT_CODE(0, container);
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}
}

static void assert_unusable(const char *id, const char *image)
{
	int status;
	struct ocre_container *container = get(context, id);

	ASSERT_STATUS(ERROR, container);
	TEST_ASSERT_EQUAL_STRING(image, ocre_container_get_image(container));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_stop(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_pause(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_unpause(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	ASSERT_STATUS(ERROR, container);
}

/* For example after an update of the firmware */
static void test_unusable(void)
{
	static const struct {
		const char *config;
		size_t size;
		const char *image;
	} invalid[] = {
		{"image=a.wasm\0runtime=missing", 28, "a.wasm"},
		{"image=a.wasm\0detached=1\0restart=new-policy", 42, "a.wasm"},
		{"image=a.wasm\0mount=x", 20, "a.wasm"},
		{"image=a.wasm\0mount=/tmp:/a:new-option", 36, "a.wasm"},
		{"image=../a", 10, "unknown"},
		{"image=a.wasm\0image_digest=sha256:1", 34, "a.wasm"},
		{"image=a.wasm\0image_digest="
		 "sha256:0000000000000000000000000000000000000000000000000000000000000000",
		 97, "a.wasm"},
		{"arg=a", 5, "unknown"},
		{"", 0, "unknown"},
	};
	const struct ocre_container_args args = {.mounts = LIST("data:/data"), .restart = "always"};

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "c"), NULL));

	fake.create_fails = true;
	reopen();
	fake.create_fails = false;
	assert_unusable("c", "image.wasm");
	TEST_ASSERT_TRUE(ocre_container_is_detached(get(context, "c")));

	/* Nothing to start is not an error */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_volume(context, "data", NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_image(context, "image.wasm", NULL));

	/* With the old firmware, it works again */

	reopen();
	TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
	ASSERT_STATUS(RUNNING, get(context, "c"));

	fake.create_fails = true;
	reopen();
	fake.create_fails = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, get(context, "c"), NULL));
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));

	tmp_mkdir("containers/bad");

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		tmp_write("containers/bad/config", invalid[i].config, invalid[i].size);
		reopen();
		assert_unusable("bad", invalid[i].image);
		TEST_ASSERT_EQUAL(i == 1, ocre_container_is_detached(get(context, "bad")));
	}

	/* Nobody knows what the last one uses */

	tmp_mkdir("volumes/other");
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_remove_volume(context, "other", NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_remove_image(context, "image.wasm", NULL));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, get(context, "bad"), NULL));
	TEST_ASSERT_FALSE(tmp_exists("containers/bad"));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_volume(context, "other", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "image.wasm", NULL));
}

static void test_no_memory(void)
{
	bool failed = true;

	create_with_policy("a", "always");
	create_with_policy("b", "always");
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "a"), NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "b"), NULL));

	/* Whatever fails, the containers are still there the next time */

	for (int i = 1; failed; i++) {
		if (context) {
			TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
		}

		fake_runtime_reuse();
		fail_alloc_start(i);
		context = ocre_create_context(tmp_dir, NULL);
		failed = fail_alloc_stop();

		TEST_ASSERT_TRUE(context || failed);
		TEST_ASSERT_TRUE(tmp_exists("containers/a/config"));
		TEST_ASSERT_TRUE(tmp_exists("containers/b/config"));
	}

	TEST_ASSERT_EQUAL_INT(2, ocre_context_get_container_count(context));

	failed = true;

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);
		const int rc = ocre_context_start_at_boot(context);
		failed = fail_alloc_stop();

		if (!rc) {
			ASSERT_STATUS(RUNNING, get(context, "a"));
			ASSERT_STATUS(RUNNING, get(context, "b"));
		}

#ifdef CONFIG_OCRE_CONTAINER_LOG_IN_RAM
		/* A container can also run without its log */

		TEST_ASSERT_TRUE(failed || !rc);
#else
		TEST_ASSERT_EQUAL(failed, rc != 0);
#endif
		reopen();
	}
}

/* If it is not known what a saved container uses, nothing can be removed */
static void test_no_memory_for_the_settings(void)
{
	bool failed = true;
	const struct ocre_container_args args = {.mounts = LIST("data:/data")};

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "image.wasm", "c", true, &args, NULL));

	for (int i = 1; failed; i++) {
		if (context) {
			TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
		}

		fake_runtime_reuse();
		fail_alloc_start(i);
		context = ocre_create_context(tmp_dir, NULL);
		failed = fail_alloc_stop();

		TEST_ASSERT_TRUE(!context || ocre_context_remove_volume(context, "data", NULL));
		TEST_ASSERT_TRUE(tmp_exists("volumes/data"));
	}
}

static void test_no_memory_for_the_marker(void)
{
	bool failed = true;

	/* A container that can be used knows if it starts after a reset */

	create_with_policy("c", "unless-stopped");
	for (int i = 1; failed; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(get(context, "c"), NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));

		fake_runtime_reuse();
		fail_alloc_start(i);
		context = ocre_create_context(tmp_dir, NULL);
		failed = fail_alloc_stop();

		struct ocre_container *c = context ? ocre_context_get_container_by_id(context, "c", NULL) : NULL;

		if (c && ocre_container_get_status(c) == OCRE_CONTAINER_STATUS_CREATED) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(c, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(c, NULL));
			ASSERT_EXIT_CODE(0, c);
			TEST_ASSERT_FALSE(tmp_exists("containers/c/restart"));
		}

		if (context) {
			TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
		}

		context = ocre_create_context(tmp_dir, NULL);
	}
}

static void test_null_arguments(void)
{
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_start_at_boot(NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_stop_containers(NULL, 1));

	/* Nothing to do */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_start_at_boot(context));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_stop_containers(context, 1000));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_settings);
	RUN_TEST(test_automatic_removal_is_not_saved);
	RUN_TEST(test_start_at_boot);
	RUN_TEST(test_user_changes_it);
	RUN_TEST(test_writes);
	RUN_TEST(test_stop_containers);
	RUN_TEST(test_end_without_errors);
	RUN_TEST(test_remove_during_kill);
	RUN_TEST(test_stop_and_start_at_the_same_time);
	RUN_TEST(test_stop_before_the_start_at_boot);
	RUN_TEST(test_failed_writes);
	RUN_TEST(test_failed_start);
	RUN_TEST(test_unusable);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_no_memory_for_the_settings);
	RUN_TEST(test_no_memory_for_the_marker);
	RUN_TEST(test_null_arguments);
	return UNITY_END();
}
