/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What the process that checks a new container tells to who has started it. The Ocre Library in it is a fake. */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ocre/ocre.h>

#include "../../../src/ocre/context.h"
#include "../../../src/ocre/util/string_array.h"
#include "../../../src/programs/common/process.h"
#include "../../../src/programs/common/shared_heap.h"

#include "error_check.h"
#include "fail_alloc.h"

/* The pointers are only compared */
static char fake_context;
static char fake_container;

static bool pipe_fails;
static bool fork_fails;

/* What happens in the process while it loads the image, and after it. Neither of them is called in this process. */
static struct ocre_container *(*load_image)(struct ocre_error *e);
static void (*clean_up)(void);

/* What the image adds to the container, and what the process that checks it tells about this */
static const char *devices[4];
static const char *warnings[4];
static struct ocre_container_additions additions;

/* More than what fits in a pipe */
static char long_text[200000];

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

/* An old kernel does not have close_range(), and /proc can be missing */
static bool kernel_is_old;
static bool proc_is_missing;

long __real_syscall(long number, long a, long b, long c, long d, long e, long f);

long __wrap_syscall(long number, long a, long b, long c, long d, long e, long f)
{
	if (kernel_is_old && number == SYS_close_range) {
		errno = ENOSYS;
		return -1;
	}

	return __real_syscall(number, a, b, c, d, e, f);
}

DIR *__real_opendir(const char *path);

DIR *__wrap_opendir(const char *path)
{
	errno = ENOENT;

	return proc_is_missing ? NULL : __real_opendir(path);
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
						   const struct ocre_container_config *config, int stdin_fd,
						   int stdout_fd, int stderr_fd,
						   struct ocre_container_additions *new_additions, struct ocre_error *e)
{
	/* If there is no memory, this is only in the process that asks */

	fail_alloc_stop();

	for (int i = 0; devices[i]; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_util_string_array_append(&new_additions->devices, devices[i]));
	}

	for (int i = 0; warnings[i]; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_util_string_array_append(&new_additions->warnings, warnings[i]));
	}

	return load_image(e);
}

void ocre_container_additions_clear(struct ocre_container_additions *old)
{
	ocre_util_string_array_free(old->devices);
	ocre_util_string_array_free(old->warnings);
	memset(old, 0, sizeof(*old));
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
	kernel_is_old = false;
	proc_is_missing = false;
	clean_up = NULL;
	memset(devices, 0, sizeof(devices));
	memset(warnings, 0, sizeof(warnings));
}

void tearDown(void)
{
	ocre_error_clear(&error);
	ocre_container_additions_clear(&additions);
}

/* The function under test does not empty the structures, so this does it, as its callers */
static int check(struct ocre_container *(*load)(struct ocre_error *e))
{
	const struct ocre_container_config config = {.image = "image.wasm"};

	load_image = load;
	error = (struct ocre_error){0};
	ocre_container_additions_clear(&additions);

	return ocre_process_check("dir", "c", &config, &additions, &error);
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
	TEST_ASSERT_NULL(additions.devices);
	TEST_ASSERT_NULL(additions.warnings);
}

/* What the image adds arrives in the other process, whatever is in the texts */
static void test_additions(void)
{
	memset(long_text, 'x', sizeof(long_text) - 1);
	devices[0] = "/data=bind,src=/a b";
	devices[1] = "/dev/null=null";
	warnings[0] = long_text;
	warnings[1] = "";
	warnings[2] = "Two\nlines";
	ASSERT_SUCCEEDS(check(load_valid) == 0);
	TEST_ASSERT_EQUAL_STRING_ARRAY(devices, additions.devices, 2);
	TEST_ASSERT_NULL(additions.devices[2]);
	TEST_ASSERT_EQUAL_STRING_ARRAY(warnings, additions.warnings, 3);
	TEST_ASSERT_NULL(additions.warnings[3]);

	/* Only one of them */

	devices[0] = NULL;
	ASSERT_SUCCEEDS(check(load_valid) == 0);
	TEST_ASSERT_NULL(additions.devices);
	TEST_ASSERT_EQUAL_STRING_ARRAY(warnings, additions.warnings, 3);

	/* If not everything has arrived, the container must not be created without it */

	devices[0] = "/dev/random=random";
	fail_alloc_start(1);

	const int rc = check(load_valid);

	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL_INT(-1, rc);
	TEST_ASSERT_EQUAL_STRING("Not enough memory", error.text);
	ocre_error_clear(&error);

	/* Nothing is added to a container that does not work */

	ASSERT_FAILS(NOT_FOUND, "Image 'image.wasm' does not exist", check(load_missing) == -1);
	TEST_ASSERT_NULL(additions.devices);
	TEST_ASSERT_NULL(additions.warnings);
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

/* A supervisor must not keep what the daemon has open, for example its clients */
static void check_open_files(void)
{
	int status;
	const int keep[] = {fcntl(STDERR_FILENO, F_DUPFD, 50)};
	const int others[] = {fcntl(STDERR_FILENO, F_DUPFD, 40), fcntl(STDERR_FILENO, F_DUPFD, 60)};

	TEST_ASSERT_GREATER_OR_EQUAL_INT(50, keep[0]);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(40, others[0]);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(60, others[1]);

	const pid_t pid = ocre_process_fork(keep, 1);

	if (!pid) {
		/* Not _exit(), which would forget the coverage */

		ocre_process_end((fcntl(keep[0], F_GETFD) < 0) | (fcntl(others[0], F_GETFD) >= 0) << 1 |
				 (fcntl(others[1], F_GETFD) >= 0) << 2);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, pid);
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);
	close(keep[0]);
	close(others[0]);
	close(others[1]);
}

static void test_open_files(void)
{
	struct rlimit limit, old_limit;

	check_open_files();

	kernel_is_old = true;
	check_open_files();

	/* This looks at all the possible ones, which can be more than a million */

	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &old_limit));
	limit = old_limit;
	limit.rlim_cur = 1024;
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &limit));
	proc_is_missing = true;
	check_open_files();
	TEST_ASSERT_EQUAL_INT(0, setrlimit(RLIMIT_NOFILE, &old_limit));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_valid);
	RUN_TEST(test_additions);
	RUN_TEST(test_reason);
	RUN_TEST(test_ended_by_a_signal);
	RUN_TEST(test_ended_without_a_reason);
	RUN_TEST(test_no_process);
	RUN_TEST(test_open_files);
	return UNITY_END();
}
