/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The requests of docs/how-it-works/ControlProtocol.md, executed with the Ocre Library as in the firmware. Only NuttX
 * and Zephyr use this, but nothing in it is for a certain system.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "execute.h"
#include "fake_stream.h"
#include "files.h"
#include "oci/info.h"
#include "oci_fixture.h"
#include "ocre_fixture.h"
#include "make_pipe.h"
#include "skipped.h"

#define CTRL_X "\x18"

/* The files of the user: a keyboard, and what they see */
static int keyboard[2];
static int screen[2];
static int errors[2];
static int fds[3];

/* What the program that waits for the container was told */
static struct ocre_container *foreground;
static int foreground_count;
static bool foreground_kept;

/* What the download does */
static bool download_fails;
static bool second_image_fails;
static char downloaded[256];

int ocre_context_download_image(struct ocre_context *ctx, const char *url, const char *name, int messages_fd,
				const struct ocre_image_options *options, struct ocre_error *error)
{
	TEST_ASSERT_EQUAL_PTR(context, ctx);
	snprintf(downloaded, sizeof(downloaded), "%s %s %s", url, name ? name : "-",
		 options->platform ? options->platform : "-");
	TEST_ASSERT_EQUAL_INT(4, write(messages_fd, "100%", 4));

	if (download_fails) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Problem with '%s'", url);
		return -1;
	}

	options->loaded(options->arg, "a:1", "sha256:aa");

	if (second_image_fails) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Problem with the second one");
		return -1;
	}

	options->loaded(options->arg, "b:2", "sha256:bb");

	return 0;
}

int ocre_context_pull_image(struct ocre_context *ctx, const char *name, int messages_fd,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	TEST_ASSERT_EQUAL_PTR(context, ctx);
	snprintf(downloaded, sizeof(downloaded), "%s %s %s%s", name, options->plain_http ? "http" : "https",
		 options->platform ? options->platform : "-", options->if_registry ? " if_registry" : "");
	TEST_ASSERT_EQUAL_INT(4, write(messages_fd, "100%", 4));

	if (download_fails) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Problem with '%s'", name);
		return -1;
	}

	options->warning(options->arg, "It is old");
	options->loaded(options->arg, NULL, "sha256:aa");

	return 0;
}

int ocre_context_login(struct ocre_context *ctx, const char *registry, const char *user, const char *password,
		       struct ocre_error *error)
{
	TEST_ASSERT_EQUAL_PTR(context, ctx);
	snprintf(downloaded, sizeof(downloaded), "%s %s %s", registry, user ? user : "-", password ? password : "-");

	if (download_fails) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Problem with '%s'", registry);
	}

	return download_fails ? -1 : 0;
}

static void set_foreground(void *arg, struct ocre_container *container, bool keep)
{
	TEST_ASSERT_EQUAL_PTR(&foreground, arg);
	foreground = container;
	foreground_kept = foreground_kept || keep;
	foreground_count++;
}

/* Send a request, without its first word and the empty line at the end. Returns the answer in the same way, until
 * the next call.
 */
static const char *execute(const char *text)
{
	static char *last;
	char message[1024];
	char *data;
	size_t len;
	struct ocre_ipc_message request, answer;
	const struct ocred_execution execution = {
		.context = context,
		.fds = fds,
		.input = keyboard[0],
		.set_foreground = set_foreground,
		.arg = &foreground,
	};

	const int size = snprintf(message, sizeof(message), "ocre 1 %s\n\n", text);

	TEST_ASSERT_EQUAL_MESSAGE(OCRE_IPC_OK, ocre_ipc_decode(message, size, false, &request), text);
	ocred_execute(&execution, &request, &answer);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_encode(&answer, true, &data, &len));
	data[len - strlen("\n\n")] = '\0';
	free(last);
	last = data;
	ocre_ipc_clear(&request);
	ocre_ipc_clear(&answer);

	return data + strlen("ocre 1 ");
}

#define ASSERT_ANSWER(expected, request)    TEST_ASSERT_EQUAL_STRING(expected, execute(request))

/* The reason for the client, and its text for the user */
#define ASSERT_ERROR(reason, text, request) assert_error("error " reason "\nmessage=", text, request)

static void assert_error(const char *start, const char *text, const char *request)
{
	char expected[512];

	snprintf(expected, sizeof(expected), "%s%s", start, text);
	ASSERT_ANSWER(expected, request);
}

/* The request waits, so it needs a thread */

static char worker_answer[256];

static int execute_worker(void *request)
{
	snprintf(worker_answer, sizeof(worker_answer), "%s", execute(request));

	return 0;
}

static void assert_worker_answer(const char *expected, struct worker *worker)
{
	worker_join(worker);
	TEST_ASSERT_EQUAL_STRING(expected, worker_answer);
}

static void open_pipe(int ends[2])
{
	make_short_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
}

static void close_pipe(int ends[2])
{
	close(ends[0]);
	close(ends[1]);
}

/* The user is gone: now the input fails. Nobody else gets the file descriptor until tearDown(). */
static void leave(void)
{
#ifdef __ZEPHYR__
	/* There, this is a pipe of the connection, which is closed when the user is gone */

	close(keyboard[1]);
	keyboard[1] = -1;
#else
	TEST_ASSERT_EQUAL_INT(keyboard[0], dup2(screen[1], keyboard[0]));
#endif
}

/* Wait until exactly this arrives */
static void expect(int fd, const char *text)
{
	char data[256] = "";
	size_t len = 0;
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	while (len < strlen(text) && poll(&pfd, 1, 5000) > 0) {
		const ssize_t n = read(fd, data + len, sizeof(data) - 1 - len);

		len += n > 0 ? n : 0;
	}

	data[len] = '\0';
	TEST_ASSERT_EQUAL_STRING(text, data);
}

void setUp(void)
{
	foreground = NULL;
	foreground_count = 0;
	foreground_kept = false;
	download_fails = false;
	second_image_fails = false;
	fake_stream_reset();
	open_pipe(keyboard);
	open_pipe(screen);
	open_pipe(errors);
	fds[0] = keyboard[0];
	fds[1] = screen[1];
	fds[2] = errors[1];
	ocre_fixture_set_up();
	fake.exit_code = OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL);
}

void tearDown(void)
{
	/* The checks of the fixture end this function after a test that failed, so close everything before them */

	ocre_deinitialize();

	close_pipe(keyboard);
	close_pipe(screen);
	close_pipe(errors);
	ocre_fixture_tear_down();
}

static void test_info(void)
{
	char expected[256];

	snprintf(expected, sizeof(expected), "ok\nversion=%s\nworkdir=%s", ocre_build_configuration.version,
		 ocre_context_get_working_directory(context));
	ASSERT_ANSWER(expected, "info");
}

static void test_create(void)
{
	ASSERT_ANSWER("ok\nid=web", "create\nimage=image.wasm\nid=web\ndetached=1\narg=--port\narg=80\nenv=A=1\\n2\n"
				    "capability=networking\ncapability=filesystem\ndevice=/dev/null=null");

	const struct fake_container *f = fake_last();

	TEST_ASSERT_EQUAL_STRING("web", f->id);
	TEST_ASSERT_EQUAL_STRING("--port", f->argv[0]);
	TEST_ASSERT_EQUAL_STRING("80", f->argv[1]);
	TEST_ASSERT_NULL(f->argv[2]);
	TEST_ASSERT_EQUAL_STRING("A=1\n2", f->envp[0]);
	TEST_ASSERT_NULL(f->envp[1]);
	TEST_ASSERT_EQUAL_STRING("networking filesystem", f->capabilities);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(f->devices, " /dev/null=null"), f->devices);

	/* An empty entrypoint is not the same as none */

	ASSERT_ANSWER("ok\nid=other", "create\nimage=image.wasm\nid=other\nentrypoint=\narg=/image.wasm\narg=80");
	TEST_ASSERT_EQUAL_STRING("80", fake_last()->argv[0]);
	ASSERT_ERROR("failed", with_reason("Failed to read the files of the image", ENOENT),
		     "create\nimage=image.wasm\nid=x\nentrypoint=/other.wasm");

	/* Without an ID, there is another one each time */

	char expected[64];
	const char *answer = execute("create\nimage=image.wasm");

	snprintf(expected, sizeof(expected), "ok\nid=%s", fake_last()->id);
	TEST_ASSERT_EQUAL_STRING(expected, answer);
	TEST_ASSERT_NOT_EQUAL(f, fake_last());
	TEST_ASSERT_EQUAL_INT(3, ocre_context_get_container_count(context));

	/* The input is a pipe, for "attach" */

	ASSERT_ANSWER("ok\nid=in", "create\nimage=image.wasm\nid=in\ndetached=1\ninteractive=1");
	ASSERT_ANSWER("ok", "start\nid=in");
#ifdef __ZEPHYR__
	/* There, fstat() only knows files. 0 is the input that is always at its end. */

	TEST_ASSERT_GREATER_THAN_INT(0, fake_last()->fds[0]);
#else
	struct stat input;

	TEST_ASSERT_EQUAL_INT(0, fstat(fake_last()->fds[0], &input));
	TEST_ASSERT_TRUE(S_ISFIFO(input.st_mode));
#endif
	finish_container(ocre_context_get_container_by_id(context, "in", NULL), fake_last());
}

#define RESTART_NOT_POSSIBLE "Only a detached container that is not automatically removed can have a restart policy"

/* All the settings arrive, also the ones that only change what happens later */
static void test_create_settings(void)
{
	ASSERT_ERROR("failed", "There is no runtime engine 'other'", "create\nimage=image.wasm\nid=a\nruntime=other");
	ASSERT_ERROR("failed", RESTART_NOT_POSSIBLE, "create\nimage=image.wasm\nid=a\nrestart=always");
	ASSERT_ERROR("failed", RESTART_NOT_POSSIBLE,
		     "create\nimage=image.wasm\nid=a\nrestart=always\ndetached=1\nauto_remove=1");
	ASSERT_ERROR("failed", with_reason("Cannot use '/missing'", ENOENT),
		     "create\nimage=image.wasm\nid=a\nmount=/missing:/data\ncapability=filesystem");
	ASSERT_ANSWER("ok", "containers");

	ASSERT_ANSWER("ok\nid=a", "create\nimage=image.wasm\nid=a\nauto_remove=1");
	fake.exit_at_once = true;
	ASSERT_ANSWER("ok\nsignal=9", "start\nid=a");

	while (ocre_context_get_container_count(context)) {
		usleep(1000);
	}
}

static void test_create_errors(void)
{
	create_container("web");
	ASSERT_ERROR("exists", "Container with ID 'web' already exists", "create\nimage=image.wasm\nid=web");
	ASSERT_ERROR("failed",
		     "Invalid characters in container ID 'WEB'. Valid are [a-z0-9_-.] (lowercase alphanumeric) and "
		     "cannot start with '.' or '-'",
		     "create\nimage=image.wasm\nid=WEB");

	ASSERT_ERROR("not_found",
		     "There is no local image 'other:1.0'. To download one, give the full name, such as "
		     "ghcr.io/user/other:1.0",
		     "create\nimage=other:1.0\nid=other");

	/* The reason of the runtime engine arrives */

	fake.create_fails = true;
	ASSERT_ERROR("failed", "The runtime engine 'wamr/wasip1' failed to create the container",
		     "create\nimage=image.wasm\nid=other");
	fake.create_error = "This is the reason";
	ASSERT_ERROR("not_found", "This is the reason", "create\nimage=image.wasm\nid=other");
	ASSERT_ANSWER("ok\nid=web\nimage=image.wasm\nstatus=created\ndetached=1", "containers");
}

static void test_containers(void)
{
	ASSERT_ANSWER("ok", "containers");

	struct ocre_container *container = start_container("b");
	struct fake_container *f = fake_last();
	store_image(tmp_dir, "other.wasm", NULL);
	ASSERT_ANSWER("ok\nid=a", "create\nimage=other.wasm\nid=a");

	/* The oldest is first */

	ASSERT_ANSWER("ok\nid=b\nimage=image.wasm\nstatus=running\ndetached=1\n"
		      "id=a\nimage=other.wasm\nstatus=created",
		      "containers");
	ASSERT_ANSWER("ok\nid=a\nimage=other.wasm\nstatus=created", "containers\nid=a");
	ASSERT_ERROR("not_found", "Container 'c' does not exist", "containers\nid=c");

	finish_container(container, f);
	ASSERT_ANSWER("ok\nid=b\nimage=image.wasm\nstatus=exited\ndetached=1", "containers\nid=b");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	ASSERT_ANSWER("ok", "kill\nid=b");
	ASSERT_ANSWER("ok\nsignal=9", "wait\nid=b");
	ASSERT_ANSWER("ok\nid=b\nimage=image.wasm\nstatus=stopped\ndetached=1", "containers\nid=b");
}

/* With "wait", the answer comes when the container has ended */
static void test_stop_and_wait(void)
{
	struct worker worker;

	ASSERT_ANSWER("ok\nid=a", "create\nimage=image.wasm\nid=a\ndetached=1");

	struct fake_container *f = fake_last();

	ASSERT_ANSWER("ok", "start\nid=a");
	ASSERT_ERROR("failed", "'1x' is not a number of milliseconds", "stop\nid=a\nwait=1x");
	ASSERT_ERROR("failed", "'-1' is not a number of milliseconds", "kill\nid=a\nwait=-1");
	ASSERT_ERROR("failed", "'99999999999999999999' is not a number of milliseconds",
		     "stop\nid=a\nwait=99999999999999999999");
	ASSERT_ERROR("failed", "'' is not a number of milliseconds", "stop\nid=a\nwait=");
	TEST_ASSERT_EQUAL_INT(0, f->stopped + f->killed);

	/* It does not end by itself */

	ASSERT_ANSWER("ok", "stop\nid=a\nwait=10");
	TEST_ASSERT_EQUAL_INT(1, f->stopped);
	TEST_ASSERT_EQUAL_INT(1, f->killed);
	ASSERT_ANSWER("ok\nid=a\nimage=image.wasm\nstatus=stopped\ndetached=1", "containers\nid=a");
	ASSERT_ERROR("not_running", "Container 'a' is not running", "stop\nid=a\nwait=10");

	ASSERT_ANSWER("ok", "start\nid=a");
	ASSERT_ANSWER("ok", "kill\nid=a\nwait=0");
	ASSERT_ANSWER("ok\nid=a\nimage=image.wasm\nstatus=stopped\ndetached=1", "containers\nid=a");

	/* The user is gone, so it is not killed anymore */

	ASSERT_ANSWER("ok", "start\nid=a");
	worker_start(&worker, execute_worker, "stop\nid=a\nwait=60000");
	leave();
	assert_worker_answer("ok", &worker);
	TEST_ASSERT_EQUAL_INT(2, f->killed);
	fake_exit(f, 0);
}

/* The files are the ones of the client, and who asked learns which container it is */
static void test_start(void)
{
	struct worker worker;

	ASSERT_ANSWER("ok\nid=a", "create\nimage=image.wasm\nid=a");

	struct fake_container *f = fake_last();

	worker_start(&worker, execute_worker, "start\nid=a");
	fake_wait_executing(f, 1);
	TEST_ASSERT_EQUAL_PTR(ocre_context_get_container_by_id(context, "a", NULL), foreground);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	TEST_ASSERT_TRUE(fake_stream_write(f, 2, "err\n"));
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	/* Somebody else must not get these files, or kill the container when they leave */

	ASSERT_ERROR("in_use", "Container 'a' is already running", "start\nid=a");
	TEST_ASSERT_EQUAL_INT(1, foreground_count);

	fake_exit(f, OCRE_W_EXITCODE(7, 0));
	assert_worker_answer("ok\nexit_code=7", &worker);
	TEST_ASSERT_NULL(foreground);
	TEST_ASSERT_EQUAL_INT(2, foreground_count);

	/* Again, and now it is killed. The files are always the ones of the client, so this changes nothing. */

#ifdef __ZEPHYR__
	ASSERT_ERROR("failed", "On this system, a container cannot use the files of the client",
		     "start\nid=a\ndirect_stdin=1\ndirect_stdout=1\ndirect_stderr=1");
	worker_start(&worker, execute_worker, "start\nid=a");
#else
	worker_start(&worker, execute_worker, "start\nid=a\ndirect_stdin=1\ndirect_stdout=1\ndirect_stderr=1");
#endif
	fake_wait_executing(f, 2);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(foreground, NULL));
	assert_worker_answer("ok\nsignal=9", &worker);

	/* Without "keep", who has told that the user is gone has to kill it. Until then, this waits. */

	TEST_ASSERT_FALSE(foreground_kept);
	leave();
	worker_start(&worker, execute_worker, "start\nid=a");
	fake_wait_executing(f, 3);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(foreground, NULL));
	assert_worker_answer("ok\nsignal=9", &worker);
}

/* The container goes on when the user is gone */
static void test_start_and_keep(void)
{
	struct worker worker;

	ASSERT_ANSWER("ok\nid=a", "create\nimage=image.wasm\nid=a");

	struct fake_container *f = fake_last();
	struct ocre_container *container = ocre_context_get_container_by_id(context, "a", NULL);

	/* If the user stays, there is no difference */

	worker_start(&worker, execute_worker, "start\nid=a\nkeep=1");
	fake_wait_executing(f, 1);
	TEST_ASSERT_TRUE(foreground_kept);
	fake_exit(f, OCRE_W_EXITCODE(7, 0));
	assert_worker_answer("ok\nexit_code=7", &worker);

	worker_start(&worker, execute_worker, "start\nid=a\nkeep=1");
	fake_wait_executing(f, 2);
	leave();
	assert_worker_answer("ok", &worker);
	TEST_ASSERT_NULL(foreground);
	TEST_ASSERT_EQUAL_INT(0, f->killed);
	ASSERT_STATUS(RUNNING, container);

	finish_container(container, f);
}

static void test_start_detached(void)
{
	struct ocre_container *container = create_container("a");

	ASSERT_ANSWER("ok", "start\nid=a");
	ASSERT_STATUS(RUNNING, container);
	ASSERT_ERROR("in_use", "Container 'a' is already running", "start\nid=a");

	/* It does not depend on who has started it */

	TEST_ASSERT_EQUAL_INT(0, foreground_count);
	finish_container(container, fake_last());
}

#ifndef __ZEPHYR__
/* A container has the files that the client has chosen, and nobody else reads or writes there */
static void test_start_with_files(void)
{
	char text[8] = "";
	struct ocre_container *container = create_container("a");
	struct fake_container *f = fake_last();

	ASSERT_ANSWER("ok", "start\nid=a\ndirect_stdin=1\ndirect_stdout=1");
	ASSERT_STATUS(RUNNING, container);
	TEST_ASSERT_TRUE(fake_stream_write(f, 1, "out\n"));
	TEST_ASSERT_TRUE(fake_stream_write(f, 2, "err\n"));
	expect(screen[0], "out\n");
	TEST_ASSERT_EQUAL_INT(-1, read(errors[0], text, sizeof(text)));

	/* Without a copy of the input, the caller could not close it */

	TEST_ASSERT_EQUAL_INT(2, write(keyboard[1], "in", 2));
	TEST_ASSERT_EQUAL_INT(2, read(f->fds[0], text, sizeof(text)));
	TEST_ASSERT_EQUAL_STRING("in", text);
	TEST_ASSERT_NOT_EQUAL_INT(keyboard[0], f->fds[0]);
	TEST_ASSERT_EQUAL_INT(0, foreground_count);

	/* It already runs, so it keeps the ones that it has */

	ASSERT_ERROR("in_use", "Container 'a' is already running", "start\nid=a\ndirect_stderr=1");
	finish_container(container, f);
}
#else
SKIPPED_TEST(test_start_with_files, "There, a container cannot use the files of the client")
#endif

static void test_wait(void)
{
	struct worker worker;
	struct ocre_container *container = create_container("a");

	ASSERT_ERROR("not_running", "Container 'a' has not started", "wait\nid=a");
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	worker_start(&worker, execute_worker, "wait\nid=a");
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	fake_exit(fake_last(), OCRE_W_EXITCODE(3, 0));
	assert_worker_answer("ok\nexit_code=3", &worker);
	ASSERT_ANSWER("ok\nexit_code=3", "wait\nid=a");

	/* An abandoned wait ends, and the container goes on */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	worker_start(&worker, execute_worker, "wait\nid=a");
	leave();
	assert_worker_answer("ok", &worker);
	ASSERT_STATUS(RUNNING, container);
	finish_container(container, fake_last());
}

/* The requests that only a running container can serve */
static void test_control(void)
{
	static const char *const requests[] = {"stop\nid=a", "kill\nid=a", "pause\nid=a", "attach\nid=a"};

	ASSERT_ANSWER("ok\nid=a", "create\nimage=image.wasm\nid=a\ndetached=1\nruntime=wamr/wasip1");

	struct fake_container *f = fake_last();

	for (int i = 0; i < 4; i++) {
		ASSERT_ERROR("not_running", "Container 'a' is not running", requests[i]);
	}

	ASSERT_ERROR("not_running", "Container 'a' is not paused", "unpause\nid=a");
	ASSERT_ANSWER("ok", "start\nid=a");
	ASSERT_ERROR("not_running", "Container 'a' is not paused", "unpause\nid=a");
	ASSERT_ANSWER("ok", "pause\nid=a");
	TEST_ASSERT_EQUAL_INT(1, f->paused);
	ASSERT_ERROR("not_running", "Container 'a' is not running", "pause\nid=a");
	ASSERT_ERROR("in_use", "Container 'a' is paused", "start\nid=a");
	ASSERT_ANSWER("ok\nid=a\nimage=image.wasm\nstatus=paused\ndetached=1", "containers\nid=a");
	ASSERT_ERROR("in_use", "Container 'a' is paused", "remove\nid=a");
	ASSERT_ANSWER("ok", "unpause\nid=a");
	TEST_ASSERT_EQUAL_INT(1, f->unpaused);
	ASSERT_ERROR("in_use", "Container 'a' is running", "remove\nid=a");

	/* It is running, so this is another problem */

	fake.pause_result = -1;
	ASSERT_ERROR("failed", "The runtime engine failed to pause container 'a'", "pause\nid=a");

	ASSERT_ANSWER("ok", "stop\nid=a");
	TEST_ASSERT_EQUAL_INT(1, f->stopped);
	ASSERT_ANSWER("ok", "kill\nid=a");
	TEST_ASSERT_EQUAL_INT(1, f->killed);
	ASSERT_ANSWER("ok\nsignal=9", "wait\nid=a");
	ASSERT_ANSWER("ok", "remove\nid=a");
	ASSERT_ANSWER("ok", "containers");
}

static void test_missing_container(void)
{
	static const char *const requests[] = {"start\nid=a",  "wait\nid=a",   "stop\nid=a",
					       "kill\nid=a",   "pause\nid=a",  "unpause\nid=a",
					       "remove\nid=a", "attach\nid=a", "logs\nid=a"};

	for (int i = 0; i < 9; i++) {
		ASSERT_ERROR("not_found", "Container 'a' does not exist", requests[i]);
	}
}

static void test_logs(void)
{
	struct worker worker;
	struct ocre_container *container = start_container("a");
	struct fake_container *f = fake_last();

	fake_stream_write(f, 1, "out\n");
	fake_stream_write(f, 2, "err\n");
	ASSERT_ANSWER("ok", "logs\nid=a");
	expect(screen[0], "out\n");
	expect(errors[0], "err\n");

	worker_start(&worker, execute_worker, "logs\nid=a\nfollow=1");
	expect(screen[0], "out\n");
	fake_stream_write(f, 1, "more\n");
	expect(screen[0], "more\n");

	leave();
	assert_worker_answer("ok", &worker);

	finish_container(container, f);
}

/* The output from before is not shown. So write until something arrives, to know that it is attached. */
static void start_attach(struct worker *worker, char *request)
{
	char data[256];

	worker_start(worker, execute_worker, request);

	do {
		fake_stream_write(fake_last(), 1, ".");
		usleep(1000);
	} while (read(screen[0], data, sizeof(data)) <= 0);

	fake_stream_write(fake_last(), 1, "\n");

	while (read(screen[0], data, sizeof(data)) <= 0 || !strchr(data, '\n')) {
		memset(data, 0, sizeof(data));
		usleep(1000);
	}
}

static void test_attach(void)
{
	char data[256];
	struct worker worker;
	struct ocre_container *container = start_container("a");
	struct fake_container *f = fake_last();

	/* The keys are only special in a terminal. These are the default ones. */

	start_attach(&worker, "attach\nid=a\nterminal=1");
	TEST_ASSERT_EQUAL_INT(2, write(keyboard[1], CTRL_X "d", 2));
	assert_worker_answer("ok\nleft=1", &worker);
	while (read(screen[0], data, sizeof(data)) > 0) {
	}

	start_attach(&worker, "attach\nid=a\nterminal=1\nkeys=a,b");
	TEST_ASSERT_EQUAL_INT(2, write(keyboard[1], "ab", 2));
	assert_worker_answer("ok\nleft=1", &worker);
	while (read(screen[0], data, sizeof(data)) > 0) {
	}

	start_attach(&worker, "attach\nid=a\nkeys=a,b");
	TEST_ASSERT_EQUAL_INT(5, write(keyboard[1], CTRL_X "dab\x03", 5));
	fake_stream_write(f, 2, "err\n");
	expect(errors[0], "err\n");
	usleep(100000);
	ASSERT_STATUS(RUNNING, container);
	finish_container(container, f);
	assert_worker_answer("ok", &worker);

	/* Now it is not running anymore */

	ASSERT_ERROR("not_running", "Container 'a' is not running", "attach\nid=a");
}

/* What the image needs and is not there, and what the user can do about it */
static void test_create_needs(void)
{
	const struct ocre_oci_info info = {
		.needs = (char *[]){"server=/dev/server=connection", NULL},
		.volumes = (char *[]){"/data", NULL},
	};

	store_image(tmp_dir, "needs", &info);

	static const char missing[] = "error failed\nmessage=The image needs more than what was given.\nmessage=";

	TEST_ASSERT_EQUAL_STRING_LEN(missing, execute("create\nimage=needs\nid=a"), strlen(missing));

	const char *answer = execute("create\nimage=needs\nid=a\nno_need=server");

	TEST_ASSERT_EQUAL_STRING_LEN("ok\n", answer, 3);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(answer, "\nid=a"), answer);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(answer, "\nwarning="), answer);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(answer, "/data"), answer);
}

static void test_images(void)
{
	char image[256];
	char expected[600];
	const struct ocre_oci_info info = {.size = 3, .created = "2026-12-20"};

	ASSERT_ANSWER("ok", "remove_image\nname=image.wasm");
	ASSERT_ANSWER("ok", "images");
	snprintf(image, sizeof(image), "digest=%s\nplatform=wasip1/wasm\nsize=3\ncreated=2026-12-20",
		 store_image(tmp_dir, "a:1", &info));
	snprintf(expected, sizeof(expected), "ok\nname=a:1\n%s", image);
	ASSERT_ANSWER(expected, "images");
	ASSERT_ANSWER(expected, "images\nname=a:1");
	ASSERT_ERROR("not_found", "Image 'b:1' does not exist", "images\nname=b:1");

	/* Without its name, and the other one is new */

	ASSERT_ANSWER("ok\nid=web", "create\nimage=a:1\nid=web");
	store_image(tmp_dir, "b:1", NULL);
	ASSERT_ANSWER("ok", "tag_image\nname=b:1\nnew_name=a:1");
	snprintf(expected, sizeof(expected), "name=\n%s", image);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(execute("images"), expected), expected);
	ASSERT_ANSWER("ok", "prune_images");
	ASSERT_ANSWER("ok", "remove\nid=web");
	snprintf(expected, sizeof(expected), "ok\nname=\n%.*s\nsize=3", 78, image);
	ASSERT_ANSWER(expected, "prune_images\ndry_run=1");
	ASSERT_ANSWER(expected, "prune_images");
	ASSERT_ANSWER("ok", "prune_images");
	TEST_ASSERT_EQUAL_STRING_LEN("ok\nname=b:1\n", execute("prune_images\nall=1\ndry_run=1"), 12);

	ASSERT_ERROR("not_found", "Image 'c:1' does not exist", "tag_image\nname=c:1\nnew_name=d:1");
	ASSERT_ANSWER("ok\nid=web", "create\nimage=b:1\nid=web");
	ASSERT_ANSWER("ok", "remove_image\nname=a:1");
	ASSERT_ERROR("in_use", "Image 'b:1' is used by container 'web'", "remove_image\nname=b:1");
	ASSERT_ANSWER("ok", "remove\nid=web");
	ASSERT_ANSWER("ok", "remove_image\nname=b:1");
	ASSERT_ERROR("not_found", "Image 'b:1' does not exist", "remove_image\nname=b:1");
}

static void test_inspect_image(void)
{
	char expected[600];
	const struct ocre_oci_info info = {.environment = (char *[]){"A=1\n2", NULL}};

	snprintf(expected, sizeof(expected),
		 "ok\nname=a:1\ndigest=%s\nplatform=wasip1/wasm\nruntime=wamr/wasip1\nsize=0\nprogram=/image.wasm\n"
		 "program_size=1\nentrypoint=/image.wasm\nenv=A=1\\n2",
		 store_image(tmp_dir, "a:1", &info));
	ASSERT_ANSWER(expected, "inspect_image\nname=a:1");
	ASSERT_ERROR("not_found", "Image 'b:1' does not exist", "inspect_image\nname=b:1");
}

#define DIGEST "sha256:383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d"

/* The files are the ones of the client */
static void test_load_and_save(void)
{
	struct bytes tar = read_archive("ocre-image.tar.gz");

	tmp_write("archive", tar.data, tar.size);
	bytes_free(&tar);

	const int fd = open(tmp_path("archive"), O_RDWR);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	fds[0] = fds[1] = fd;
	ASSERT_ANSWER("ok\nname=ghcr.io/user/hello:1.0\ndigest=" DIGEST, "load");
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
	ASSERT_ANSWER("ok\nname=a:1\ndigest=" DIGEST, "load\nname=a:1\nplatform=wasip1/wasm");
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
	ASSERT_ERROR("not_found", "Image 'missing:1' does not exist", "save\nname=a:1\nname=missing:1");
	TEST_ASSERT_EQUAL_INT(0, ftruncate(fds[1], 0));
	ASSERT_ANSWER("ok", "save\nname=a:1\nname=ghcr.io/user/hello:1.0");
	close(fd);
}

#define LOADED "ok\nname=a:1\ndigest=sha256:aa\nname=b:2\ndigest=sha256:bb"

static void test_download(void)
{
	ASSERT_ANSWER(LOADED, "load\nname=c\nurl=http://host/file\nplatform=wasip1/arm");
	TEST_ASSERT_EQUAL_STRING("http://host/file c wasip1/arm", downloaded);
	expect(errors[0], "100%");
	ASSERT_ANSWER(LOADED, "load\nurl=http://host/file");
	TEST_ASSERT_EQUAL_STRING("http://host/file - -", downloaded);

	/* The first one is stored */
	second_image_fails = true;
	ASSERT_ANSWER("error failed\nname=a:1\ndigest=sha256:aa\nmessage=Problem with the second one",
		      "load\nurl=http://host/file");

	download_fails = true;
	ASSERT_ERROR("failed", "Problem with 'http://host/file'", "load\nurl=http://host/file");
}

static void test_pull(void)
{
	ASSERT_ANSWER("ok\nwarning=It is old\ndigest=sha256:aa", "pull\nname=a.b/c\nplain_http=1\nplatform=wasip1/arm");
	TEST_ASSERT_EQUAL_STRING("a.b/c http wasip1/arm", downloaded);
	expect(errors[0], "100%");
	ASSERT_ANSWER("ok\nwarning=It is old\ndigest=sha256:aa", "pull\nname=a.b/c");
	TEST_ASSERT_EQUAL_STRING("a.b/c https -", downloaded);

	download_fails = true;
	ASSERT_ERROR("not_found", "Problem with 'a.b/c'", "pull\nname=a.b/c");
}

static void test_login(void)
{
	ASSERT_ANSWER("ok", "login\nregistry=ghcr.io\nuser=me\npassword=secret");
	TEST_ASSERT_EQUAL_STRING("ghcr.io me secret", downloaded);
	ASSERT_ANSWER("ok", "logout\nregistry=ghcr.io");
	TEST_ASSERT_EQUAL_STRING("ghcr.io - -", downloaded);

	download_fails = true;
	ASSERT_ERROR("failed", "Problem with 'ghcr.io'", "login\nregistry=ghcr.io\nuser=me\npassword=secret");
}

static void test_volumes(void)
{
	ASSERT_ANSWER("ok", "volumes");
	ASSERT_ANSWER("ok\nid=web", "create\nimage=image.wasm\nid=web\nmount=data:/data\ncapability=filesystem");
	ASSERT_ANSWER("ok\nname=data", "volumes");
	ASSERT_ERROR("in_use", "Volume 'data' is used by container 'web'", "remove_volume\nname=data");
	ASSERT_ANSWER("ok", "remove\nid=web");
	ASSERT_ANSWER("ok", "remove_volume\nname=data");

	/* An image with this name is something else */

	tmp_write("images/data", "x", 1);
	ASSERT_ERROR("not_found", "Volume 'data' does not exist", "remove_volume\nname=data");
	ASSERT_ANSWER("ok", "volumes");
}

/* An answer without one of its fields would be wrong */
static void test_without_memory(void)
{
	create_container("a");

	for (int i = 1;; i++) {
		struct ocre_ipc_message answer;
		const struct ocre_ipc_message request = {.request = OCRE_IPC_CONTAINERS};
		const struct ocred_execution execution = {.context = context};

		fail_alloc_start(i);
		ocred_execute(&execution, &request, &answer);
		const bool failed = fail_alloc_stop();

		TEST_ASSERT_EQUAL_INT(failed, answer.failed || answer.error);
		ocre_ipc_clear(&answer);

		if (!failed) {
			break;
		}
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_info);
	RUN_TEST(test_create);
	RUN_TEST(test_create_settings);
	RUN_TEST(test_create_errors);
	RUN_TEST(test_containers);
	RUN_TEST(test_stop_and_wait);
	RUN_TEST(test_start);
	RUN_TEST(test_start_and_keep);
	RUN_TEST(test_start_detached);
	RUN_TEST(test_start_with_files);
	RUN_TEST(test_wait);
	RUN_TEST(test_control);
	RUN_TEST(test_missing_container);
	RUN_TEST(test_logs);
	RUN_TEST(test_attach);
	RUN_TEST(test_images);
	RUN_TEST(test_volumes);
	RUN_TEST(test_create_needs);
	RUN_TEST(test_inspect_image);
	RUN_TEST(test_load_and_save);
	RUN_TEST(test_download);
	RUN_TEST(test_pull);
	RUN_TEST(test_login);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
