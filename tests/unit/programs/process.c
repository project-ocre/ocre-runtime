/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What the process that checks a new container tells to who has started it. The Ocre Library in it is a fake. */

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../../../src/ocre/context.h"
#include "../../../src/programs/common/process.h"
#include "../../../src/programs/common/shared_heap.h"

#include "error_check.h"

/* The pointers are only compared */
static char fake_context;
static char fake_container;

static bool pipe_fails;
static bool fork_fails;

/* What happens in the process while it loads the image, and after it. Neither of them is called in this process. */
static struct ocre_container *(*load_image)(struct ocre_error *e);
static void (*clean_up)(void);

int __real_pipe2(int ends[2], int flags);

int __wrap_pipe2(int ends[2], int flags)
{
	errno = EMFILE;

	return pipe_fails ? -1 : __real_pipe2(ends, flags);
}

pid_t __real_fork(void);

pid_t __wrap_fork(void)
{
	errno = EAGAIN;

	return fork_fails ? -1 : __real_fork();
}

int ocre_initialize(const struct ocre_runtime_vtable *const vtable[])
{
	return 0;
}

void ocre_deinitialize(void)
{
	if (clean_up) {
		clean_up();
	}
}

struct ocre_context *ocre_context_create(const char *workdir, void *shared_heap, size_t shared_heap_size,
					 bool keep_containers, struct ocre_error *e)
{
	return (struct ocre_context *)&fake_context;
}

int ocre_context_close(struct ocre_context *context)
{
	return 0;
}

struct ocre_container *ocre_context_load_container(struct ocre_context *context, const char *container_id,
						   const struct ocre_container_config *config, bool saved, int stdin_fd,
						   int stdout_fd, int stderr_fd, struct ocre_error *e)
{
	return load_image(e);
}

/* The process that checks a container never does this */

void *ocre_shared_heap_map(const char *workdir, size_t size)
{
	return NULL;
}

int ocre_container_start(struct ocre_container *container, struct ocre_error *e)
{
	return -1;
}

int ocre_container_stop(struct ocre_container *container, struct ocre_error *e)
{
	return -1;
}

int ocre_container_wait(struct ocre_container *container, int *status, int cancel_fd, struct ocre_error *e)
{
	return -1;
}

void setUp(void)
{
	pipe_fails = false;
	fork_fails = false;
	clean_up = NULL;
}

void tearDown(void)
{
	ocre_error_clear(&error);
}

/* The function under test does not empty the structure, so this does it, as its callers */
static int check(struct ocre_container *(*load)(struct ocre_error *e))
{
	const struct ocre_container_config config = {.image = "image.wasm"};

	load_image = load;
	error = (struct ocre_error){0};

	return ocre_process_check("dir", "c", &config, &error);
}

static struct ocre_container *load_valid(struct ocre_error *e)
{
	return (struct ocre_container *)&fake_container;
}

static struct ocre_container *load_missing(struct ocre_error *e)
{
	ocre_error_set(e, OCRE_ERROR_NOT_FOUND, "Image 'image.wasm' does not exist");
	return NULL;
}

/* More than what fits in a pipe */
static char long_text[200000];

static struct ocre_container *load_long_text(struct ocre_error *e)
{
	ocre_error_set(e, OCRE_ERROR_FAILED, "%s", long_text);
	return NULL;
}

/* For example an error in the runtime engine, or the system has no memory. No sanitizer can handle this signal. */
static struct ocre_container *load_killed(struct ocre_error *e)
{
	kill(getpid(), SIGKILL);
	return NULL;
}

static struct ocre_container *load_exits(struct ocre_error *e)
{
	_exit(3);
	return NULL;
}

static void clean_up_killed(void)
{
	kill(getpid(), SIGKILL);
}

static void test_valid(void)
{
	ASSERT_SUCCEEDS(check(load_valid) == 0);
}

static void test_reason(void)
{
	ASSERT_FAILS(NOT_FOUND, "Image 'image.wasm' does not exist", check(load_missing) == -1);

	memset(long_text, 'x', sizeof(long_text) - 1);
	ASSERT_FAILS(FAILED, long_text, check(load_long_text) == -1);
}

static void test_ended_by_a_signal(void)
{
	ASSERT_FAILS(FAILED, "The image 'image.wasm' cannot be used: the process that loads it was ended by signal 9",
		     check(load_killed) == -1);

	/* What it told before is more useful */

	clean_up = clean_up_killed;
	ASSERT_FAILS(NOT_FOUND, "Image 'image.wasm' does not exist", check(load_missing) == -1);

	/* A container that only works in the first moment does not work */

	ASSERT_FAILS(FAILED, "The image 'image.wasm' cannot be used: the process that loads it was ended by signal 9",
		     check(load_valid) == -1);
}

static void test_ended_without_a_reason(void)
{
	ASSERT_FAILS(FAILED, "The image 'image.wasm' cannot be used", check(load_exits) == -1);
}

static void test_no_process(void)
{
	pipe_fails = true;
	ASSERT_FAILS(FAILED, "Failed to create a pipe", check(load_valid) == -1);

	pipe_fails = false;
	fork_fails = true;
	ASSERT_FAILS(FAILED, "Failed to create a process: Resource temporarily unavailable", check(load_valid) == -1);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_valid);
	RUN_TEST(test_reason);
	RUN_TEST(test_ended_by_a_signal);
	RUN_TEST(test_ended_without_a_reason);
	RUN_TEST(test_no_process);
	return UNITY_END();
}
