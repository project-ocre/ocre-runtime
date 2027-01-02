/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pty.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/local_address.h>

#include "../../unit/common/capture.h"
#include "../../unit/common/http_server.h"
#include "daemon.h"

#include "../apps/image.h"
#include "../apps/sleep_wasm.h"
#include "../list_containers.h"
#include "../memory.h"
#include "../../unit/common/skipped.h"

/* Tests for the daemon and the client command line, that do not make sense for the Ocre Library */

#define POLL_INTERVAL_US 20000
#define POLL_COUNT	 500 /* 10 seconds */

extern char **environ;

static struct ocre_context *context;

/* This one only exits when it is killed */
#define WORKDIR	    "./src/ocre/var/lib/ocre"
#define SLEEP_IMAGE "sleep"

#include "../supervisor.h"

void setUp(void)
{
	static bool has_image;

	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);

	if (!has_image) {
		write_image(context, SLEEP_IMAGE, sleep_wasm, sizeof(sleep_wasm));
		has_image = true;
	}
}

void tearDown(void)
{
	ocre_destroy_context(context);
}

/* Helpers */

static int raw_connect(void)
{
	int s = ocre_platform_local_connect(daemon_socket);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);

	/* A missing response should fail the test instead of blocking it */

	const struct timeval timeout = {.tv_sec = 5};
	TEST_ASSERT_EQUAL_INT(0, setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)));

	return s;
}

static void assert_end_of_connection(int s)
{
	char byte;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, recv(s, &byte, 1, 0), "The daemon did not close the connection");
}

/* Receive an answer. The socket stays open. */
static struct ocre_ipc_message raw_next_answer(int s)
{
	static char buffer[65536];
	size_t received = 0;
	struct ocre_ipc_message answer;

	while (!ocre_ipc_find_end(buffer, received)) {
		ssize_t n = recv(s, buffer + received, sizeof(buffer) - received, 0);
		TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, n, "No answer");
		received += n;
	}

	TEST_ASSERT_EQUAL_size_t_MESSAGE(ocre_ipc_find_end(buffer, received), received, "There is more after it");
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, ocre_ipc_decode(buffer, received, true, &answer));

	return answer;
}

/* Receive an answer and close the socket */
static struct ocre_ipc_message raw_answer(int s)
{
	struct ocre_ipc_message answer = raw_next_answer(s);

	/* After some errors, the daemon does not know where the next request would begin */

	if (ocre_ipc_is_last(answer.error)) {
		assert_end_of_connection(s);
	}

	close(s);

	return answer;
}

static int raw_request(const char *text)
{
	int s = raw_connect();
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(s, text, strlen(text), NULL, 0));

	return s;
}

/* Send a request that is refused, and check that a message tells the user why */
static void assert_refused(const char *text, enum ocre_ipc_error error, const char *message)
{
	struct ocre_ipc_message answer = raw_answer(raw_request(text));

	TEST_ASSERT_EQUAL_MESSAGE(error, answer.error, text);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(message, ocre_ipc_get(&answer, "message"), text);
	ocre_ipc_clear(&answer);
}

static void assert_error(int s, enum ocre_ipc_error error)
{
	struct ocre_ipc_message answer = raw_answer(s);

	TEST_ASSERT_EQUAL(error, answer.error);
	ocre_ipc_clear(&answer);
}

/* Run a shell command, and get its output. The output only ends when nothing else holds the pipe. */
static int run(const char *command, char *output, size_t size)
{
	size_t len = 0;

	FILE *f = popen(command, "r");
	TEST_ASSERT_NOT_NULL(f);

	/* Do not wait forever if something is wrong. The machine can be very slow. */

	while (len < size - 1) {
		struct pollfd pfd = {.fd = fileno(f), .events = POLLIN};
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, 60000), "The output did not end");

		ssize_t n = read(pfd.fd, output + len, size - 1 - len);
		if (n <= 0) {
			break;
		}
		len += n;
	}

	output[len] = '\0';

	int status = pclose(f);

	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static pid_t spawn_cli(char *const argv[])
{
	pid_t pid;
	TEST_ASSERT_EQUAL_INT(0, posix_spawn(&pid, OCRE_CLI_PATH, NULL, NULL, argv, environ));

	return pid;
}

static struct ocre_container *wait_for_status(const char *id, ocre_container_status_t status)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		struct ocre_container *container = ocre_context_get_container_by_id(context, id, NULL);
		if (container && ocre_container_get_status(container) == status) {
			return container;
		}

		usleep(POLL_INTERVAL_US);
	}

	TEST_FAIL_MESSAGE("Timeout waiting for the container status");

	return NULL;
}

static struct ocre_container *start_sleep(const char *id)
{
	struct ocre_container *container = ocre_context_create_container(context, SLEEP_IMAGE, id, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	return container;
}

/* Protocol */

void test_error_not_found(void)
{
	static const char *const requests[] = {"containers", "wait", "stop", "kill", "pause", "unpause", "remove"};

	for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
		char text[64];

		snprintf(text, sizeof(text), "ocre 1 %s\nid=does-not-exist\n\n", requests[i]);
		assert_error(raw_request(text), OCRE_IPC_ERROR_NOT_FOUND);
	}

	assert_error(raw_request("ocre 1 images\nname=does-not-exist\n\n"), OCRE_IPC_ERROR_NOT_FOUND);
	assert_error(raw_request("ocre 1 remove_image\nname=does-not-exist\n\n"), OCRE_IPC_ERROR_NOT_FOUND);
	assert_error(raw_request("ocre 1 remove_volume\nname=does-not-exist\n\n"), OCRE_IPC_ERROR_NOT_FOUND);
}

/* A program only looks at the reasons */
void test_error_reasons(void)
{
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "new", false, NULL, NULL));

	assert_error(raw_request("ocre 1 wait\nid=new\n\n"), OCRE_IPC_ERROR_NOT_RUNNING);
	assert_error(raw_request("ocre 1 kill\nid=new\n\n"), OCRE_IPC_ERROR_NOT_RUNNING);

	/* It is killed at once, and the number does not tell for how long the answer can take */

	start_sleep("killed");
	assert_error(raw_request("ocre 1 kill\nid=killed\nwait=0\n\n"), OCRE_IPC_OK);
	assert_error(raw_request("ocre 1 remove\nid=killed\n\n"), OCRE_IPC_OK);

	start_sleep("busy");
	assert_error(raw_request("ocre 1 unpause\nid=busy\n\n"), OCRE_IPC_ERROR_NOT_RUNNING);
	assert_refused("ocre 1 remove\nid=busy\n\n", OCRE_IPC_ERROR_IN_USE, "Container 'busy' is running");
	assert_refused("ocre 1 remove_image\nname=" SLEEP_IMAGE "\n\n", OCRE_IPC_ERROR_IN_USE,
		       "Image '" SLEEP_IMAGE "' is used by container 'busy'");
	assert_refused("ocre 1 create\nid=new\nimage=return0\n\n", OCRE_IPC_ERROR_EXISTS,
		       "Container with ID 'new' already exists");
	assert_error(raw_request("ocre 1 create\nimage=does-not-exist\n\n"), OCRE_IPC_ERROR_NOT_FOUND);
	assert_error(raw_request("ocre 1 create\nimage=return0\nruntime=other\n\n"), OCRE_IPC_ERROR_FAILED);

	/* This does not tell if there is another file */

	assert_error(raw_request("ocre 1 images\nname=../containers\n\n"), OCRE_IPC_ERROR_FAILED);
	assert_error(raw_request("ocre 1 images\nname=../missing\n\n"), OCRE_IPC_ERROR_FAILED);
	assert_error(raw_request("ocre 1 remove_image\nname=../containers\n\n"), OCRE_IPC_ERROR_FAILED);
	assert_error(raw_request("ocre 1 remove_volume\nname=../containers\n\n"), OCRE_IPC_ERROR_NOT_FOUND);
}

/* The rules are in the unit tests. This is what a client in another language gets. */
void test_refused_requests(void)
{
	static char large[OCRE_IPC_REQUEST_MAX + 2];
	static const struct {
		const char *request;
		enum ocre_ipc_error error;
		const char *message;
	} requests[] = {
		{"GET / HTTP/1.1\r\nHost: x\n\n", OCRE_IPC_ERROR_MALFORMED, "This is not a message of Ocre"},
		{"ocre 1 info\n\nx", OCRE_IPC_ERROR_MALFORMED,
		 "There is a zero byte in the message, or something after it"},
		{"ocre 1 kill\n\n", OCRE_IPC_ERROR_MALFORMED, "The request 'kill' needs the field 'id'"},
		{"ocre 1 restart\nid=a\n\n", OCRE_IPC_ERROR_UNKNOWN_REQUEST, "There is no request 'restart'"},
		{"ocre 2 containers\n\n", OCRE_IPC_ERROR_VERSION,
		 "ocred speaks version 1 of the protocol, and the client speaks version 2"},

		/* A setting of a newer client must not be lost in silence */

		{"ocre 1 create\nid=id\nimage=return0\nread_only=1\n\n", OCRE_IPC_ERROR_UNKNOWN_FIELD,
		 "The request 'create' has no field 'read_only'"},

		/* This client could have another way to send the files. It must know that this is what we do not have.
		 */

		{"ocre 1 start\nid=id\nfiles=shared\n\n", OCRE_IPC_ERROR_UNKNOWN_FIELD,
		 "The request 'start' has no field 'files'"},

		/* We do not wait for the end of it */

		{large, OCRE_IPC_ERROR_TOO_LARGE, "The request is larger than 65535 bytes"},
	};

	memset(large, 'a', sizeof(large) - 1);
	memcpy(large, "ocre 1 kill\nid=", 15);

	for (size_t i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
		assert_refused(requests[i].request, requests[i].error, requests[i].message);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_error_start_without_stdio(void)
{
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "id", false, NULL, NULL));

	assert_refused("ocre 1 start\nid=id\n\n", OCRE_IPC_ERROR_MALFORMED, "Expected 3 file descriptors, but got 0");
}

/* ocre_platform_local_send() refuses to send this many */
static void send_with_fds(int s, const char *data, size_t len, int fd_count)
{
	union {
		struct cmsghdr header;
		char buffer[CMSG_SPACE(sizeof(int) * 16)];
	} control;

	TEST_ASSERT_LESS_OR_EQUAL_INT(16, fd_count);
	memset(&control, 0, sizeof(control));

	struct iovec iov = {.iov_base = (void *)data, .iov_len = len};
	struct msghdr msg = {
		.msg_iov = &iov,
		.msg_iovlen = 1,
		.msg_control = control.buffer,
		.msg_controllen = CMSG_SPACE(sizeof(int) * fd_count),
	};

	struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
	cmsg->cmsg_level = SOL_SOCKET;
	cmsg->cmsg_type = SCM_RIGHTS;
	cmsg->cmsg_len = CMSG_LEN(sizeof(int) * fd_count);

	for (int i = 0; i < fd_count; i++) {
		int fd = STDERR_FILENO;
		memcpy(CMSG_DATA(cmsg) + i * sizeof(int), &fd, sizeof(int));
	}

	TEST_ASSERT_EQUAL_INT(len, sendmsg(s, &msg, 0));
}

void test_error_start_with_too_many_fds(void)
{
	struct ocre_container *container = ocre_context_create_container(context, "return0", "id", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	static const char request[] = "ocre 1 start\nid=id\n\n";
	const size_t len = sizeof(request) - 1;

	/* All in the same message. More than 4, because one more can fit in the padding of the control buffer. */

	for (int count = OCRE_IPC_STDIO_COUNT + 1; count <= 16; count++) {
		int s = raw_connect();
		send_with_fds(s, request, len, count);
		assert_error(s, OCRE_IPC_ERROR_MALFORMED);
	}

	/* In different messages */

	int s = raw_connect();
	send_with_fds(s, request, 1, 2);
	usleep(POLL_INTERVAL_US);
	send_with_fds(s, request + 1, len - 1, 2);
	assert_error(s, OCRE_IPC_ERROR_MALFORMED);

	/* Not enough, and for a request that does not need them */

	s = raw_connect();
	send_with_fds(s, request, len, 2);
	assert_error(s, OCRE_IPC_ERROR_MALFORMED);

	s = raw_connect();
	send_with_fds(s, "ocre 1 info\n\n", 13, 3);
	assert_error(s, OCRE_IPC_ERROR_MALFORMED);

	/* It should never start */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));
}

/* A daemon that always sends the same text, to a single client. Returns its process. */
static pid_t start_fake_daemon(const char *text)
{
	char path[80];
	struct sockaddr_un address;

	snprintf(path, sizeof(path), "%s.fake", daemon_socket);
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_address(path, &address));

	int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
	TEST_ASSERT_EQUAL_INT(0, bind(listener, (struct sockaddr *)&address, sizeof(address)));
	TEST_ASSERT_EQUAL_INT(0, listen(listener, 1));

	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (pid == 0) {
		char request[256];

		int s = accept(listener, NULL, NULL);
		bool ok = recv(s, request, sizeof(request), 0) > 0 &&
			  !ocre_platform_local_send(s, text, strlen(text), NULL, 0);
		_exit(ok ? 0 : 1);
	}

	close(listener);
	setenv("OCRE_SOCKET", path, 1);

	return pid;
}

static void stop_fake_daemon(pid_t pid)
{
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(pid));
	unlink(getenv("OCRE_SOCKET"));
	setenv("OCRE_SOCKET", daemon_socket, 1);
}

static void count_volume(void *arg, const char *name)
{
	TEST_ASSERT_EQUAL_STRING("good", name);
	(*(int *)arg)++;
}

/* Call a function of the client library with a daemon that sends this. Returns the text of the error. */
static const char *get_error_from(const char *text)
{
	int count = 0;
	static char reason[256];
	struct ocre_error error;

	pid_t pid = start_fake_daemon(text);
	struct ocre_context *fake = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(fake);

	/* The library itself writes nothing to the terminal */

	capture_start();
	const int rc = ocre_context_get_volumes(fake, count_volume, &count, &error);
	capture_stop();

	TEST_ASSERT_LESS_THAN_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, error.code);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	snprintf(reason, sizeof(reason), "%s", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(fake));
	stop_fake_daemon(pid);

	return reason;
}

static const char *get_working_directory_from(const char *text, bool expected)
{
	static char directory[64];

	pid_t pid = start_fake_daemon(text);
	struct ocre_context *fake = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(fake);

	capture_start();
	const char *workdir = ocre_context_get_working_directory(fake);
	capture_stop();

	TEST_ASSERT_EQUAL_MESSAGE(expected, workdir != NULL, text);
	snprintf(directory, sizeof(directory), "%s", workdir ? workdir : "");
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(fake));
	stop_fake_daemon(pid);

	TEST_ASSERT_EQUAL_STRING("", captured_stderr);

	return directory;
}

void test_another_daemon(void)
{
	/* A newer daemon can send more */

	TEST_ASSERT_EQUAL_STRING("/a\n", get_working_directory_from("ocre 1 ok\nnew=1\nworkdir=/a\\n\n\n", true));
	TEST_ASSERT_EQUAL_STRING("", get_working_directory_from("ocre 1 ok\n\n", false));

	/* The user has to see both versions, but only once */

	TEST_ASSERT_EQUAL_STRING(
		"Invalid answer: ocred speaks version 2 of the protocol, and the client speaks version 1",
		get_error_from("ocre 2 error version\nmessage=text\n\n"));
}

/* The messages of the daemon go to the terminal of the user. There can be several lines. */
void test_messages_of_the_daemon(void)
{
	TEST_ASSERT_EQUAL_STRING("first ?[2J\nsecond?line",
				 get_error_from("ocre 1 error something_new\nmessage=first \033[2J\n"
						"other=x\nmessage=second\\nline\n\n"));
}

static void count_image(void *arg, const struct ocre_image *image)
{
	TEST_ASSERT_EQUAL_STRING("good", image->name);
	(*(int *)arg)++;
}

static void count_container(void *arg, const struct ocre_container_info *info)
{
	TEST_ASSERT_EQUAL_STRING("good", info->id);
	(*(int *)arg)++;
}

static void check_list(enum ocre_ipc_request request, const char *fields, int expected, bool valid)
{
	int rc;
	int count = 0;
	char text[256];

	snprintf(text, sizeof(text), "ocre 1 ok\n%s\n", fields);

	pid_t pid = start_fake_daemon(text);
	struct ocre_context *fake = ocre_create_context(NULL, NULL);

	if (request == OCRE_IPC_IMAGES) {
		rc = ocre_context_get_images(fake, NULL, count_image, &count, NULL);
	} else if (request == OCRE_IPC_VOLUMES) {
		rc = ocre_context_get_volumes(fake, count_volume, &count, NULL);
	} else {
		rc = ocre_context_get_containers(fake, NULL, count_container, &count, NULL);
	}

	ocre_destroy_context(fake);
	stop_fake_daemon(pid);

	TEST_ASSERT_EQUAL_INT_MESSAGE(expected, count, fields);
	TEST_ASSERT_EQUAL_INT_MESSAGE(valid ? 0 : -1, rc, fields);
}

/* These go to the terminal of the user, so nothing strange can be there */
void test_invalid_lists(void)
{
	static const char *const invalid[] = {
		"name=good\n",
		"name=\033[2J\nsize=1\ndigest=a\n",
		"name=good\nsize=\ndigest=a\n",
		"name=good\nsize=-1\ndigest=a\n",
		"name=good\nsize=1\\n\ndigest=a\n",
		"name=good\nsize=1\ndigest=\033[2J\n",
		"name=good\nsize=1\ndigest=a\nplatform=\033[2J\n",
		"name=good\nsize=1\ndigest=a\ncreated=\033[2J\n",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		check_list(OCRE_IPC_IMAGES, invalid[i], 0, false);
	}

	/* The order in an entry does not matter, except for the first one. There can be new fields. */

	check_list(OCRE_IPC_IMAGES, "name=good\nsize=1\nname=good\nnew=1\ndigest=0a\nsize=20\n", 2, true);
	check_list(OCRE_IPC_IMAGES, "name=good\nsize=1\nname=good\n", 1, false);
	check_list(OCRE_IPC_IMAGES, "", 0, true);
	check_list(OCRE_IPC_VOLUMES, "name=good\n", 1, true);
	check_list(OCRE_IPC_VOLUMES, "name=good\nname=../good\n", 1, false);
	check_list(OCRE_IPC_CONTAINERS, "id=good\nimage=a\nid=good\nimage=a\nstatus=new\ndetached=1\n", 2, true);
	check_list(OCRE_IPC_CONTAINERS, "id=good\nimage=a\nid=\033[2J\nimage=a\n", 1, false);
	check_list(OCRE_IPC_CONTAINERS, "id=good\nimage=\033[2J\n", 0, false);
	check_list(OCRE_IPC_CONTAINERS, "id=good\n", 0, false);
}

void test_partial_request(void)
{
	/* One byte at a time */

	static const char request[] = "ocre 1 containers\n\n";

	int s = raw_connect();

	for (size_t i = 0; i < sizeof(request) - 1; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(s, &request[i], 1, NULL, 0));
		usleep(POLL_INTERVAL_US);
	}

	struct ocre_ipc_message answer = raw_answer(s);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
	TEST_ASSERT_NULL(ocre_ipc_get(&answer, "id"));
	ocre_ipc_clear(&answer);
}

void test_idle_client(void)
{
	/* These should not prevent others from being served */

	int idle = raw_connect();
	int incomplete = raw_request("ocre 1 containers\n");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	close(idle);
	close(incomplete);
}

/* Send one more request on a connection */
static void raw_send(int s, const char *text)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(s, text, strlen(text), NULL, 0));
}

static void assert_next(int s, const char *text, enum ocre_ipc_error error)
{
	raw_send(s, text);

	struct ocre_ipc_message answer = raw_next_answer(s);

	TEST_ASSERT_EQUAL_MESSAGE(error, answer.error, text);
	ocre_ipc_clear(&answer);
}

static void test_many_requests_on_a_connection(void)
{
	const int s = raw_connect();

	assert_next(s, "ocre 1 create\nid=a\nimage=return1\n\n", OCRE_IPC_OK);
	assert_next(s, "ocre 1 create\nid=a\nimage=return1\n\n", OCRE_IPC_ERROR_EXISTS);
	assert_next(s, "ocre 1 pause\nid=a\n\n", OCRE_IPC_ERROR_NOT_RUNNING);

	/* A request in several parts, and one with files */

	raw_send(s, "ocre 1 cont");
	usleep(50000);
	assert_next(s, "ainers\n\n", OCRE_IPC_OK);

	static const char start[] = "ocre 1 start\nid=a\n\n";
	const int null = open("/dev/null", O_RDWR | O_CLOEXEC);
	const int fds[OCRE_IPC_STDIO_COUNT] = {null, null, null};

	for (int i = 0; i < 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(s, start, strlen(start), fds, OCRE_IPC_STDIO_COUNT));

		struct ocre_ipc_message answer = raw_next_answer(s);

		TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
		TEST_ASSERT_EQUAL_STRING("1", ocre_ipc_get(&answer, "exit_code"));
		ocre_ipc_clear(&answer);
	}

	close(null);
	assert_next(s, "ocre 1 wait\nid=a\n\n", OCRE_IPC_OK);
	assert_next(s, "ocre 1 remove\nid=a\n\n", OCRE_IPC_OK);

	/* It can shut down its side after the last one */

	raw_send(s, "ocre 1 info\n\n");
	TEST_ASSERT_EQUAL_INT(0, shutdown(s, SHUT_WR));
	assert_error(s, OCRE_IPC_OK);

	const int other = raw_connect();

	assert_next(other, "ocre 1 info\n\n", OCRE_IPC_OK);
	assert_next(other, "ocre 1 nothing\n\n", OCRE_IPC_ERROR_UNKNOWN_REQUEST);
	assert_end_of_connection(other);
	close(other);
}

/* All the places are taken, but not all of them by somebody who does something. The daemon has 1024. */
static int count_daemon_children(void)
{
	char command[64];
	char output[64];

	snprintf(command, sizeof(command), "pgrep -c -P %d", (int)daemon_pid);
	run(command, output, sizeof(output));

	return atoi(output);
}

/* The daemon knows that a request has ended when its process has ended, which is after the answer */
static void wait_for_daemon_children(int count)
{
	for (int i = 0; i < POLL_COUNT && count_daemon_children() != count; i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_EQUAL_INT(count, count_daemon_children());
}

/* The process of the request has started, and has ended */
static void wait_for_answer_and_daemon_children(int s, int count)
{
	struct pollfd pfd = {.fd = s, .events = POLLIN};

	TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 10000));
	wait_for_daemon_children(count);
}

static void test_idle_clients_make_place(void)
{
	static int silent[1024];
	struct rlimit limit;

	/* We need more than the daemon, which has the same limit */

	TEST_ASSERT_EQUAL_INT(0, getrlimit(RLIMIT_NOFILE, &limit));

	if (limit.rlim_cur < 2048) {
		TEST_IGNORE_MESSAGE("This needs 2048 open files. Check the hard limit with: ulimit -Hn");
	}

	const int waiting = raw_connect();
	const int unread = raw_connect();
	const int first = raw_connect();
	const int second = raw_connect();
	struct ocre_container *container = start_sleep("id");

	/* The client library has a connection too, and the oldest request of all */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
	wait_for_daemon_children(1); /* The supervisor of the container */
	raw_send(waiting, "ocre 1 wait\nid=id\n\n");

	/* This one reads its answer later, so the others go first */

	raw_send(unread, "ocre 1 info\n\n");
	wait_for_answer_and_daemon_children(unread, 2);
	assert_next(first, "ocre 1 info\n\n", OCRE_IPC_OK);
	wait_for_daemon_children(2);
	assert_next(second, "ocre 1 info\n\n", OCRE_IPC_OK);
	wait_for_daemon_children(2);

	for (int i = 0; i < 1019; i++) {
		silent[i] = raw_connect();
	}

	/* The one of the library is closed for this one, and the first one for the next. Both stay open. */

	for (int i = 1019; i < 1021; i++) {
		silent[i] = raw_connect();
		assert_next(silent[i], "ocre 1 info\n\n", OCRE_IPC_OK);
	}

	struct ocre_ipc_message answer = raw_next_answer(first);

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_CLOSING, answer.error);
	ocre_ipc_clear(&answer);
	assert_end_of_connection(first);
	answer = raw_next_answer(unread);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
	ocre_ipc_clear(&answer);
	assert_next(second, "ocre 1 info\n\n", OCRE_IPC_OK);
	assert_next(unread, "ocre 1 info\n\n", OCRE_IPC_OK);

	/* The library does not notice anything */

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* There are always enough that do nothing. Somebody who waits for an answer never has to go. */

	for (int i = 1021; i < 1024; i++) {
		silent[i] = raw_connect();
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	assert_error(waiting, OCRE_IPC_OK);

	for (int i = 0; i < 1024; i++) {
		close(silent[i]);
	}

	close(unread);
	close(first);
	close(second);
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
}

/* The clients that do nothing have all the files that the daemon can open. One in the network needs several. */
static void test_idle_clients_give_files_back(void)
{
	char output[1024];
	static const char script[] =
		"import re, resource, socket, subprocess\n"
		"daemon = subprocess.Popen(['" OCRED_PATH "', '-w', './other', '-H', './other.sock', '-H',\n"
		"    'tcp://127.0.0.1:0', '--allow-tcp-without-key'], stderr=subprocess.PIPE, text=True,\n"
		"    preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_NOFILE, (64, 64)))\n"
		"port = None\n"
		"while not port: port = re.search(r'tcp://127.0.0.1:([0-9]+)', daemon.stderr.readline())\n"
		"def ask(s):\n"
		"    s.settimeout(20); s.sendall(b'ocre 1 info\\n\\n')\n"
		"    data = b''\n"
		"    while not data.endswith(b'\\n\\n'):\n"
		"        part = s.recv(1000)\n"
		"        if not part: return 'closed'\n"
		"        data += part\n"
		"    return data.decode().split('\\n')[0]\n"
		"clients = []\n"
		"try:\n"
		"    for i in range(80):\n"
		"        clients.append(socket.socket(socket.AF_UNIX)); clients[-1].connect('./other.sock')\n"
		"    print(ask(clients[-1]))\n"
		"    for i in range(2):\n"
		"        clients.append(socket.create_connection(('127.0.0.1', int(port[1]))))\n"
		"        print(ask(clients[-1]))\n"
		"    print(ask(clients[-1]))\n"
		"finally: daemon.terminate(); print(daemon.wait())\n";

	setenv("SCRIPT", script, 1);
	TEST_ASSERT_EQUAL_INT_MESSAGE(
		0,
		run("rm -rf ./other ./other.*; mkdir ./other && timeout 60 python3 -c \"$SCRIPT\" 2>&1", output,
		    sizeof(output)),
		output);
	unsetenv("SCRIPT");
	TEST_ASSERT_EQUAL_STRING("ocre 1 ok\nocre 1 ok\nocre 1 ok\nocre 1 ok\n0\n", output);
}

/* The same, but nobody has read the last answer yet. The number of files is not the same in each build. */
static void test_reading_clients_give_files_back(void)
{
	char output[1024];
	static const char script[] =
		"import re, resource, select, socket, subprocess, time\n"
		"def try_with(count):\n"
		"    daemon = subprocess.Popen(['" OCRED_PATH "', '-w', './other', '-H', './other.sock', '-H',\n"
		"        'tcp://127.0.0.1:0', '--allow-tcp-without-key'], stderr=subprocess.PIPE, text=True,\n"
		"        preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_NOFILE, (64, 64)))\n"
		"    port = None\n"
		"    while not port: port = re.search(r'tcp://127.0.0.1:([0-9]+)', daemon.stderr.readline())\n"
		"    try:\n"
		"        readers = []\n"
		"        for i in range(count):\n"
		"            readers.append(socket.socket(socket.AF_UNIX)); readers[-1].connect('./other.sock')\n"
		"            readers[-1].sendall(b'ocre 1 info\\n\\n'); select.select(readers[-1:], [], [], 20)\n"
		"        children = '/proc/%d/task/%d/children' % (daemon.pid, daemon.pid)\n"
		"        while open(children).read(): time.sleep(0.01)\n"
		"        client = socket.create_connection(('127.0.0.1', int(port[1]))); client.settimeout(20)\n"
		"        client.sendall(b'ocre 1 info\\n\\n')\n"
		"        answers = [s.recv(1000)[:9] for s in [client] + readers]\n"
		"        return answers == [b'ocre 1 ok'] * (count + 1)\n"
		"    finally: daemon.terminate(); daemon.wait()\n"
		"print([count for count in range(46, 61) if not try_with(count)])\n";

	setenv("SCRIPT", script, 1);
	TEST_ASSERT_EQUAL_INT_MESSAGE(
		0,
		run("rm -rf ./other ./other.*; mkdir ./other && timeout 60 python3 -c \"$SCRIPT\" 2>&1", output,
		    sizeof(output)),
		output);
	unsetenv("SCRIPT");
	TEST_ASSERT_EQUAL_STRING("[]\n", output);
}

/* A connection can be there for a long time without a request, and then the daemon ends */
static void test_connected_client_when_the_daemon_ends(void)
{
	char output[1024];
	static const char script[] =
		"import socket, subprocess, sys, time\n"
		"daemon = subprocess.Popen(['" OCRED_PATH "', '-w', './other', '-H', './other.sock'], "
		"stderr=subprocess.DEVNULL)\n"
		"def connect():\n"
		"    for _ in range(200):\n"
		"        s = socket.socket(socket.AF_UNIX); s.settimeout(20)\n"
		"        try: s.connect('./other.sock'); return s\n"
		"        except OSError: time.sleep(0.1)\n"
		"def ask(s, text):\n"
		"    s.sendall(text)\n"
		"    data = b''\n"
		"    while not data.endswith(b'\\n\\n'): data += s.recv(1000)\n"
		"    return data\n"
		"s = connect(); silent = connect()\n"
		"for _ in range(2): print(ask(s, b'ocre 1 containers\\n\\n'))\n"
		"started = time.monotonic(); daemon.terminate(); print(daemon.wait())\n"
		"print(time.monotonic() - started < 5)\n"
		"for client in s, silent: print(client.recv(1000), client.recv(1000))\n";

	setenv("SCRIPT", script, 1);
	TEST_ASSERT_EQUAL_INT_MESSAGE(
		0,
		run("rm -rf ./other ./other.*; mkdir ./other && python3 -c \"$SCRIPT\" 2>&1", output, sizeof(output)),
		output);
	unsetenv("SCRIPT");
	TEST_ASSERT_EQUAL_STRING("b'ocre 1 ok\\n\\n'\nb'ocre 1 ok\\n\\n'\n0\nTrue\n"
				 "b'ocre 1 error closing\\n\\n' b''\nb'ocre 1 error closing\\n\\n' b''\n",
				 output);
}

/* What systemd does with a service that has "Type=notify" */
void test_daemon_tells_when_it_is_ready(void)
{
	char output[2048];
	static const char script[] =
		"import os, socket, subprocess, sys\n"
		"for name in ('./other.notify', '\\0ocre-test-%d' % os.getpid(), 'x' * 200):\n"
		"    s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)\n"
		"    s.settimeout(20)\n"
		"    if len(name) < 100: s.bind(name)\n"
		"    daemon = subprocess.Popen(['" OCRED_PATH "', '-w', './other', '-H', './other.sock'],\n"
		"        env={**os.environ, 'NOTIFY_SOCKET': name.replace('\\0', '@')}, stderr=subprocess.PIPE, "
		"text=True)\n"
		"    if len(name) < 100:\n"
		"        print(s.recv(100).decode(), flush=True)\n"
		"        subprocess.run(['" OCRE_CLI_PATH "', '-H', './other.sock', 'ps'], check=True)\n"
		"    else:\n"
		"        print(next(line for line in daemon.stderr if 'systemd' in line), end='', flush=True)\n"
		"    daemon.terminate(); daemon.communicate(); print(daemon.returncode, flush=True)\n";

	setenv("SCRIPT", script, 1);
	TEST_ASSERT_EQUAL_INT_MESSAGE(
		0,
		run("rm -rf ./other ./other.*; mkdir ./other && python3 -c \"$SCRIPT\" 2>&1", output, sizeof(output)),
		output);
	unsetenv("SCRIPT");
	TEST_ASSERT_EQUAL_STRING("READY=1\nID\tSTATUS\tIMAGE\n0\nREADY=1\nID\tSTATUS\tIMAGE\n0\n"
				 "Failed to tell systemd that the daemon is ready: the path is too long\n0\n",
				 output);
}

/* The daemon ends while a client still has not sent its request. After it, nothing of the daemon is left that could
 * start a container. The command runs before the end of the daemon.
 *
 * Without the signal of the daemon, a helper would still be there for about 8 seconds, because it waits 10 seconds for
 * a request. One that has ended can still be a zombie, if nobody collects it.
 */
static void end_with_idle_client(const char *command)
{
	char output[1024];

	setenv("BEFORE", command, 1);
	TEST_ASSERT_EQUAL_INT_MESSAGE(
		0,
		run("rm -rf ./other ./other.* && mkdir ./other && { " OCRED_PATH
		    " -w ./other -H ./other.sock > /dev/null & pid=$!; "
		    "for i in $(seq 100); do " OCRE_CLI_PATH " -H ./other.sock ps > /dev/null 2>&1 && break; "
		    "sleep 0.1; done; "
		    "python3 -c 'import socket, sys; s = socket.socket(socket.AF_UNIX); s.connect(\"./other.sock\"); "
		    "s.sendall(b\"ocre 1 contai\"); print(\"connected\", flush=True); print(s.recv(100))' > "
		    "./other.txt & "
		    "client=$!; for i in $(seq 100); do grep -q connected ./other.txt && pgrep -P $pid > ./other.pids "
		    "&& break; sleep 0.1; done; "
		    "eval \"$BEFORE\"; kill $pid; timeout 20 tail -s 0.1 --pid=$pid -f /dev/null; "
		    "is_there() { for helper in $(cat ./other.pids); do "
		    "grep -q '^State:[[:space:]]*[^Z[:space:]]' /proc/$helper/status 2> /dev/null && return; done; "
		    "return 1; }; "
		    "for i in $(seq 50); do is_there || break; sleep 0.1; done; is_there && echo still there; "
		    "wait $client; cat ./other.txt; }",
		    output, sizeof(output)),
		output);
	unsetenv("BEFORE");
	TEST_ASSERT_EQUAL_STRING("connected\nb''\n", output);
}

void test_idle_client_when_the_daemon_ends(void)
{
	end_with_idle_client("true");

	/* Now it cannot know the containers, so it gives up sooner */

	end_with_idle_client("rm -r ./other/containers && touch ./other/containers");
}

void test_client_gone_before_response(void)
{
	for (int i = 0; i < 100; i++) {
		close(raw_request("ocre 1 containers\n\n"));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_many_clients(void)
{
	/* More than the daemon handles at the same time. The others have to wait for their turn. */

	int sockets[200];
	const int count = sizeof(sockets) / sizeof(sockets[0]);

	/* The backlog is limited, so connect() blocks until the daemon accepts some. So, send the requests right away.
	 */

	for (int i = 0; i < count; i++) {
		sockets[i] = raw_request("ocre 1 containers\n\n");
	}

	for (int i = 0; i < count; i++) {
		assert_error(sockets[i], OCRE_IPC_OK);
	}
}

/* Containers */

void test_long_id(void)
{
	char id[201];
	memset(id, 'a', sizeof(id) - 1);
	id[sizeof(id) - 1] = '\0';

	struct ocre_container *container = ocre_context_create_container(context, "return0", id, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_STRING(id, ocre_container_get_id(container));
	TEST_ASSERT_EQUAL_PTR(container, ocre_context_get_container_by_id(context, id, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The answer with all of them is much larger than what the client reads at once */
void test_many_containers(void)
{
	struct ocre_container *containers[300];
	struct ocre_container *list[301];

	for (int i = 0; i < 300; i++) {
		char id[128];

		snprintf(id, sizeof(id), "%0100d", i);
		containers[i] = ocre_context_create_container(context, "return0", id, false, NULL, NULL);
		TEST_ASSERT_NOT_NULL(containers[i]);
	}

	TEST_ASSERT_EQUAL_INT(300, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(300, list_containers(context, list, 301));

	for (int i = 0; i < 300; i++) {
		TEST_ASSERT_EQUAL_PTR(containers[i], list[i]);
	}
}

/* Somebody has damaged the files of a container. The others are still there, and the user can remove this one. */
void test_list_with_a_broken_container(void)
{
	char output[1024];
	static const char *const configs[] = {"garbage", "image=\033[31mX"};

	for (size_t i = 0; i < sizeof(configs) / sizeof(configs[0]); i++) {
		TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "broken", false, NULL, NULL));

		FILE *f = fopen(WORKDIR "/containers/broken/config", "w");
		TEST_ASSERT_NOT_NULL(f);

		/* Each setting ends with a zero byte */

		fwrite(configs[i], 1, strlen(configs[i]) + 1, f);
		fclose(f);

		/* The ones after it are also there */

		TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "good", false, NULL, NULL));

		TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " ps", output, sizeof(output)));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "good\tCREATED\treturn0\n"), output);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "broken\tERROR\tunknown\n"), output);
		TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " rm broken", output, sizeof(output)));
		TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " rm good", output, sizeof(output)));
	}
}

/* There is only one message, and it says what the user wanted to do */
void test_messages_of_the_cli(void)
{
	char output[1024];

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_CLI_PATH " image ls other 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("Failed to get image: Image 'other:latest' does not exist\n", output);
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_CLI_PATH " wait other 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("Failed to get container: Container 'other' does not exist\n", output);
}

void test_start_and_remove_while_running(void)
{
	struct ocre_container *container = start_sleep("id");

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* It is still fine */

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_exit_status(void)
{
	int status = -1;

	struct ocre_container *container = ocre_context_create_container(context, "return1", NULL, false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
}

void test_start_not_executed(void)
{
	/* It is accepted, and then it exits because the runtime engine cannot instantiate it: it has one page of
	 * memory, and a byte of data far after its end
	 */

	static const uint8_t image[] = {
		0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x60, 0x00, 0x00, 0x03, 0x02,
		0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x13, 0x02, 0x06, 'm',	'e',  'm',  'o',  'r',
		'y',  0x02, 0x00, 0x06, '_',  's',  't',  'a',	'r',  't',  0x00, 0x00, 0x0a, 0x04, 0x01, 0x02,
		0x00, 0x0b, 0x0b, 0x0b, 0x01, 0x00, 0x41, 0x80, 0x80, 0x80, 0x80, 0x04, 0x0b, 0x01, 'x',
	};

	write_image(context, "invalid", image, sizeof(image));

	for (int detached = 0; detached <= 1; detached++) {
		int status = 0;

		struct ocre_container *container =
			ocre_context_create_container(context, "invalid", NULL, detached, NULL, NULL);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
		TEST_ASSERT_EQUAL_INT(OCRE_EXIT_CODE_NOT_EXECUTED, OCRE_WEXITSTATUS(status));
		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}
}

void test_multiple_waiters(void)
{
	pid_t waiters[3];
	struct ocre_container *container = start_sleep("id");
	const pid_t supervisor = get_supervisor("id");

	TEST_ASSERT_TRUE(wait_until_idle(supervisor, 0));

	const int files = count_open_files(supervisor);

	for (int i = 0; i < 3; i++) {
		waiters[i] = spawn_cli((char *[]){OCRE_CLI_PATH, "wait", "id", NULL});
	}

	TEST_ASSERT_TRUE_MESSAGE(wait_until_idle(supervisor, files + 3), "Not all of them wait");

	/* One of them gives up. It should not affect anybody else. */

	kill(waiters[0], SIGKILL);
	TEST_ASSERT_EQUAL_INT(-1, daemon_wait(waiters[0]));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(waiters[1]));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(waiters[2]));
}

void test_foreground_client_gone(void)
{
	pid_t cli = spawn_cli((char *[]){OCRE_CLI_PATH, "run", "-n", "fg", SLEEP_IMAGE, NULL});

	wait_for_status("fg", OCRE_CONTAINER_STATUS_RUNNING);

	kill(cli, SIGKILL);
	TEST_ASSERT_EQUAL_INT(-1, daemon_wait(cli));

	/* It should be killed */

	struct ocre_container *container = wait_for_status("fg", OCRE_CONTAINER_STATUS_STOPPED);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The client has another process, which does not use Ocre at all. The daemon still has to notice that the client is
 * gone. */
static void test_foreground_client_with_a_worker(void)
{
	int ready[2];
	pid_t worker = -1;
	struct ocre_container *container = ocre_context_create_container(context, SLEEP_IMAGE, "fg", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, pipe2(ready, O_CLOEXEC));

	const pid_t client = fork();

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, client);

	if (!client) {
		/* Now there is a connection, and the next process gets a copy of it */

		ocre_container_get_status(container);
		worker = fork();

		if (!worker) {
			pause();
			_exit(0);
		}

		_exit(worker < 0 || write(ready[1], &worker, sizeof(worker)) != sizeof(worker) ||
		      ocre_container_start(container, NULL));
	}

	close(ready[1]);
	TEST_ASSERT_EQUAL_INT(sizeof(worker), read(ready[0], &worker, sizeof(worker)));
	wait_for_status("fg", OCRE_CONTAINER_STATUS_RUNNING);
	TEST_ASSERT_EQUAL_INT(0, kill(client, SIGKILL));
	TEST_ASSERT_EQUAL_INT(-1, daemon_wait(client));
	wait_for_status("fg", OCRE_CONTAINER_STATUS_STOPPED);

	/* The other one was there all the time */

	TEST_ASSERT_EQUAL_INT(0, kill(worker, SIGKILL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	close(ready[0]);
}

static void *wait_for_container(void *container)
{
	ocre_container_wait(container, NULL, -1, NULL);

	return NULL;
}

/* The same, but another thread is in the middle of a request when the client makes the other process */
static void test_foreground_client_with_a_worker_during_a_request(void)
{
	int ready[2];
	int go[2];
	char byte = 0;
	pid_t worker = -1;
	struct ocre_container *other = start_sleep("other");
	struct ocre_container *container = ocre_context_create_container(context, SLEEP_IMAGE, "fg", false, NULL, NULL);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, pipe2(ready, O_CLOEXEC));
	TEST_ASSERT_EQUAL_INT(0, pipe2(go, O_CLOEXEC));
	wait_for_daemon_children(1); /* The supervisor of the container */

	const pid_t client = fork();

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, client);

	if (!client) {
		pthread_t thread;

		/* This is the only request until the thread ends, so its connection is the one for the next request */

		if (pthread_create(&thread, NULL, wait_for_container, other) || read(go[0], &byte, 1) != 1) {
			_exit(1);
		}

		worker = fork();

		if (!worker) {
			pause();
			_exit(0);
		}

		_exit(worker < 0 || write(ready[1], &worker, sizeof(worker)) != sizeof(worker) ||
		      pthread_join(thread, NULL) || ocre_container_start(container, NULL));
	}

	close(ready[1]);
	wait_for_daemon_children(2); /* The request of the thread */
	TEST_ASSERT_EQUAL_INT(1, write(go[1], &byte, 1));
	TEST_ASSERT_EQUAL_INT(sizeof(worker), read(ready[0], &worker, sizeof(worker)));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(other, NULL));
	wait_for_status("fg", OCRE_CONTAINER_STATUS_RUNNING);
	TEST_ASSERT_EQUAL_INT(0, kill(client, SIGKILL));
	TEST_ASSERT_EQUAL_INT(-1, daemon_wait(client));
	wait_for_status("fg", OCRE_CONTAINER_STATUS_STOPPED);
	TEST_ASSERT_EQUAL_INT(0, kill(worker, SIGKILL));
	close(ready[0]);
	close(go[0]);
	close(go[1]);
}

/* Who has started the container does not wait for it anymore, but wants it to go on */
static void check_keep(bool crash)
{
	int cancel[2], input[2], output[2];
	int status = -1;
	char text[64];

	TEST_ASSERT_EQUAL_INT(0, pipe2(cancel, O_CLOEXEC));
	TEST_ASSERT_EQUAL_INT(0, pipe2(input, O_CLOEXEC));
	TEST_ASSERT_EQUAL_INT(0, pipe2(output, O_CLOEXEC));

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", "fg", false, &(const struct ocre_container_args){.stdin_fd = input[0]}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_set_foreground(container, output[1], output[1]));

	if (crash) {
		pid_t pid = fork();
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

		if (!pid) {
			_exit(ocre_container_start_and_wait(container, NULL, cancel[0], NULL));
		}

		wait_for_status("fg", OCRE_CONTAINER_STATUS_RUNNING);
		TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));
		TEST_ASSERT_EQUAL_INT(-1, daemon_wait(pid));
		close(cancel[1]);
	} else {
		/* The daemon does not even have the request yet. The container still starts. */

		close(cancel[1]);
		TEST_ASSERT_EQUAL_INT(1, ocre_container_start_and_wait(container, &status, cancel[0], NULL));
		TEST_ASSERT_EQUAL_INT(-1, status);
	}

	/* The daemon closes our files. So now it knows that the client is gone. */

	close(output[1]);
	TEST_ASSERT_EQUAL_INT(0, read(output[0], text, sizeof(text)));

	/* The other functions can also be cancelled */

	wait_for_status("fg", OCRE_CONTAINER_STATUS_RUNNING);
	TEST_ASSERT_EQUAL_INT(1, ocre_container_wait(container, &status, cancel[0], NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_container_logs(container, true, cancel[0], STDOUT_FILENO, STDERR_FILENO, NULL));
	TEST_ASSERT_EQUAL_INT(-1, status);

	/* The container still does its work, until the end. Its output is in the log. */

	TEST_ASSERT_EQUAL_INT(6, write(input[1], "hello\n", 6));
	close(input[1]);
	close(input[0]);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, 0), status);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " logs fg", text, sizeof(text)));
	TEST_ASSERT_EQUAL_STRING("hello\n", text);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	close(cancel[0]);
	close(output[0]);
}

void test_foreground_cancelled(void)
{
	check_keep(false);
}

void test_foreground_client_crashed_with_keep(void)
{
	check_keep(true);
}

void test_half_closed_client(void)
{
	/* The client will not send anything else, but it still wants the response */

	struct ocre_container *container = start_sleep("id");

	int s = raw_request("ocre 1 wait\nid=id\n\n");
	TEST_ASSERT_EQUAL_INT(0, shutdown(s, SHUT_WR));

	usleep(300000);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	struct ocre_ipc_message answer = raw_answer(s);
	TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
	TEST_ASSERT_EQUAL_STRING("9", ocre_ipc_get(&answer, "signal"));
	TEST_ASSERT_NULL(ocre_ipc_get(&answer, "exit_code"));
	ocre_ipc_clear(&answer);
}

void test_many_waiters(void)
{
	/* These should not prevent somebody from killing the container */

	int sockets[200];
	const int count = sizeof(sockets) / sizeof(sockets[0]);

	struct ocre_container *container = start_sleep("id");

	for (int i = 0; i < count; i++) {
		sockets[i] = raw_request("ocre 1 wait\nid=id\n\n");
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	for (int i = 0; i < count; i++) {
		assert_error(sockets[i], OCRE_IPC_OK);
	}
}

void test_too_many_waiters(void)
{
	/* The daemon must keep some processes for the request to kill the container */

	int sockets[600];
	int refused = 0;
	const int count = sizeof(sockets) / sizeof(sockets[0]);

	struct ocre_container *container = start_sleep("id");

	for (int i = 0; i < count; i++) {
		sockets[i] = raw_request("ocre 1 wait\nid=id\n\n");
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	for (int i = 0; i < count; i++) {
		struct ocre_ipc_message answer = raw_answer(sockets[i]);

		if (answer.error) {
			TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_BUSY, answer.error);
			refused++;
		}

		ocre_ipc_clear(&answer);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, refused);
	TEST_ASSERT_LESS_THAN_INT(count / 2, refused);
}

void test_directory_of_a_container_deleted(void)
{
	/* Everything about the container is there, so it does not exist anymore */

	char output[1024];

	struct ocre_container *container = ocre_context_create_container(context, "return0", "id", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	TEST_ASSERT_EQUAL_INT(0, run("rm -r " WORKDIR "/containers/id", output, sizeof(output)));

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "id", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_remove_from_another_context(void)
{
	struct ocre_context *other = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(other);

	struct ocre_container *container = ocre_context_create_container(context, "return0", "id", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(other, container, NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* Each context has its own handle */

	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(other, ocre_context_get_container_by_id(other, "id", NULL), NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(other));
}

void test_container_replaced_by_another_client(void)
{
	char output[1024];

	struct ocre_container *container = ocre_context_create_container(context, "return0", "id", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);

	const char *old_image = ocre_container_get_image(container);
	TEST_ASSERT_EQUAL_STRING("return0", old_image);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " rm id", output, sizeof(output)));
	TEST_ASSERT_NULL(ocre_container_get_image(container));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " create -n id return1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("return1", ocre_container_get_image(container));

	/* It is valid until the handle is destroyed */

	TEST_ASSERT_EQUAL_STRING("return0", old_image);
}

void test_no_leaked_fds(void)
{
	/* The daemon accepts clients before it opens everything. After it serves one, it is ready. */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	int before = count_open_files(daemon_pid);

	for (int i = 0; i < 10; i++) {
		struct ocre_container *container =
			ocre_context_create_container(context, "return0", NULL, false, NULL, NULL);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
		TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "does-not-exist", NULL));
		close(raw_connect());
	}

	/* The daemon handles the connections asynchronously, so it can take a while to close the last ones. Do not
	 * count again after this, because it could be accepting the last one only now. A leak is there in all the
	 * iterations.
	 */

	int after = count_open_files(daemon_pid);

	for (int i = 0; i < POLL_COUNT && after > before; i++) {
		usleep(POLL_INTERVAL_US);
		after = count_open_files(daemon_pid);
	}

	TEST_ASSERT_LESS_OR_EQUAL_INT(before, after);
}

#ifndef OCRE_TEST_SANITIZER
/* It is about 0.3 MB. The daemon does not start the runtime engine, so check the next test for its memory. */
void test_memory_without_containers(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_LESS_THAN_INT(4 * 1024, anonymous_memory_kb(daemon_pid));
}

/* Add the children of these processes to an array, with at most this many. Returns the new number of processes in it.
 */
static int add_children(const pid_t *parents, int parent_count, pid_t *children, int count, int max)
{
	const struct dirent *entry;

	DIR *dir = opendir("/proc");
	TEST_ASSERT_NOT_NULL(dir);

	while ((entry = readdir(dir))) {
		int ppid;
		char state;
		char path[300];

		snprintf(path, sizeof(path), "/proc/%s/stat", entry->d_name);

		FILE *f = atoi(entry->d_name) > 0 ? fopen(path, "r") : NULL;
		if (!f) {
			continue;
		}

		const bool valid = fscanf(f, "%*d (%*[^)]) %c %d", &state, &ppid) == 2 && state != 'Z';

		fclose(f);

		for (int i = 0; valid && i < parent_count && count < max; i++) {
			if (parents[i] == ppid) {
				children[count++] = atoi(entry->d_name);
			}
		}
	}

	closedir(dir);

	return count;
}

static int memory_of_processes_kb(const pid_t *processes, int count)
{
	int total = 0;

	for (int i = 0; i < count; i++) {
		total += anonymous_memory_kb(processes[i]);
	}

	return total;
}

/* More than 8 MB for each container if its stack has the default size of the system, or if the runtime engine uses the
 * whole stack of the main thread
 */
void test_memory_of_containers(void)
{
	struct ocre_container *containers[8];
	const int count = sizeof(containers) / sizeof(containers[0]);
	pid_t supervisors[2 * sizeof(containers) / sizeof(containers[0])];
	pid_t processes[2 * sizeof(containers) / sizeof(containers[0])];
	pid_t others[2 * sizeof(containers) / sizeof(containers[0])];
	int supervisor_count = 0;
	int process_count = 0;
	int other_count = 0;

	for (int i = 0; i < count; i++) {
		containers[i] = ocre_context_create_container(context, SLEEP_IMAGE, NULL, true, NULL, NULL);
		TEST_ASSERT_NOT_NULL(containers[i]);
	}

	for (int i = 0; i < count; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[i], NULL));
	}

	/* The helpers that started them are about to exit. Then the daemon adopts the supervisors, and each of these
	 * has the process of its container. As long as there is a helper, it is in the place of its supervisor, and the
	 * process of the container is one level below the others.
	 */

	for (int i = 0; i < POLL_COUNT && (supervisor_count != count || process_count != count || other_count); i++) {
		usleep(POLL_INTERVAL_US);
		supervisor_count = add_children(&daemon_pid, 1, supervisors, 0, 2 * count);
		process_count = add_children(supervisors, supervisor_count, processes, 0, 2 * count);
		other_count = add_children(processes, process_count, others, 0, 2 * count);
	}

	TEST_ASSERT_EQUAL_INT(count, supervisor_count);
	TEST_ASSERT_EQUAL_INT(count, process_count);
	TEST_ASSERT_EQUAL_INT(0, other_count);

	const int supervisor_memory = memory_of_processes_kb(supervisors, count);
	const int memory = memory_of_processes_kb(processes, count);

	for (int i = 0; i < count; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(containers[i], NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(containers[i], NULL, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[i], NULL));
	}

	printf("Memory of each container: %d kB, and %d kB for its supervisor\n", memory / count,
	       supervisor_memory / count);
	TEST_ASSERT_LESS_THAN_INT(count * 4 * 1024, memory);
	TEST_ASSERT_LESS_THAN_INT(count * 4 * 1024, supervisor_memory);
}
#else
SKIPPED_TEST(test_memory_without_containers, "A sanitizer needs much more memory than the processes of Ocre")
SKIPPED_TEST(test_memory_of_containers, "A sanitizer needs much more memory than the processes of Ocre")
#endif

/* Arguments and standard streams */

void test_arguments(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run print_args one '' 'with space' four", output, sizeof(output)));

	TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=one\nargv[2]=\nargv[3]=with space\nargv[4]=four\n"));
}

void test_large_arguments(void)
{
	/* This does not fit in a single packet of 4 kB. It might also not fit in the pipe, so the container must be
	 * detached to read its output while it runs.
	 */

	static char large[20001];
	static char output[25000];

	memset(large, 'x', sizeof(large) - 1);

	int fds[2];
	TEST_ASSERT_EQUAL_INT(0, pipe(fds));

	const struct ocre_container_args args = {.argv = (const char *[]){large, "end", NULL}, .stdout_fd = fds[1]};
	struct ocre_container *container =
		ocre_context_create_container(context, "print_args", NULL, true, &args, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	close(fds[1]);

	size_t len = 0;
	ssize_t n;
	while ((n = read(fds[0], output + len, sizeof(output) - 1 - len)) > 0) {
		len += n;
	}
	close(fds[0]);

	const char *line = strstr(output, "argv[1]=");
	TEST_ASSERT_NOT_NULL(line);
	TEST_ASSERT_EQUAL_MEMORY(large, line + strlen("argv[1]="), sizeof(large) - 1);
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[2]=end\n"));
}

void test_too_large_arguments(void)
{
	static char large[OCRE_IPC_REQUEST_MAX + 1];
	memset(large, 'x', sizeof(large) - 1);

	const struct ocre_container_args args = {.argv = (const char *[]){large, NULL}};

	TEST_ASSERT_NULL(ocre_context_create_container(context, "print_args", NULL, false, &args, NULL));
}

void test_foreground_stdio(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run("echo Zirigdum | " OCRE_CLI_PATH " run cat", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("Zirigdum\n", output);
}

void test_start_stdio(void)
{
	/* The output goes to whoever starts the container, not to who created it */

	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " create -n id print_args x", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);

	/* Also check that it can be done again */

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " start id", output, sizeof(output)));
		TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=x\n"));
	}
}

void test_detached_stdio(void)
{
	/* If the container held the pipe, this would block forever */

	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run -d -n id " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);

	wait_for_status("id", OCRE_CONTAINER_STATUS_RUNNING);
}

void test_detached_explicit_stdin(void)
{
	/* A detached container has no input, unless told otherwise */

	int in[2], out[2];
	char output[16] = {0};
	size_t len = 0;
	ssize_t n;

	TEST_ASSERT_EQUAL_INT(0, pipe(in));
	TEST_ASSERT_EQUAL_INT(0, pipe(out));
	TEST_ASSERT_EQUAL_INT(5, write(in[1], "hello", 5));
	close(in[1]);

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", NULL, true, &(const struct ocre_container_args){.stdin_fd = in[0], .stdout_fd = out[1]},
		NULL);
	int rc = ocre_container_start(container, NULL);

	close(in[0]);
	close(out[1]);

	TEST_ASSERT_EQUAL_INT(0, rc);

	while ((n = read(out[0], output + len, sizeof(output) - 1 - len)) > 0) {
		len += n;
	}
	close(out[0]);

	TEST_ASSERT_EQUAL_STRING("hello", output);
}

void test_kill_blocked_on_stdin(void)
{
	int fds[2];
	TEST_ASSERT_EQUAL_INT(0, pipe(fds));

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", "stdin", true, &(const struct ocre_container_args){.stdin_fd = fds[0]}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* Give it some time to get to read() */

	usleep(300000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	close(fds[0]);
	close(fds[1]);
}

void test_closed_stdout(void)
{
	/* The reader of the pipe is gone. The daemon should not get a SIGPIPE. */

	int fds[2];
	TEST_ASSERT_EQUAL_INT(0, pipe(fds));
	close(fds[0]);

	struct ocre_container *container = ocre_context_create_container(
		context, "print_args", NULL, false, &(const struct ocre_container_args){.stdout_fd = fds[1]}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	close(fds[1]);

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
}

/* Command line */

void test_cli_socket_option(void)
{
	char command[256];
	char output[1024];

	snprintf(command, sizeof(command), "OCRE_SOCKET=/does/not/exist " OCRE_CLI_PATH " -H %s ps", daemon_socket);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_CLI_PATH " -H /does/not/exist ps", output, sizeof(output)));
}

void test_daemon_invalid_options(void)
{
	static const char *const options[] = {
		"-x",
		"argument",
		"-H",
		"-H ''",
		"-w ''",
		"-P ''",
		"-G ''",
		"-G a -G b",
		"-w a -w b",
		"-P a -P b",
		"-H http://a",
		"-H tcp://a:x",
		"-H a -H b -H c -H d -H e -H f -H g -H h -H i",
	};
	char command[256];
	char output[4096];

	for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); i++) {
		snprintf(command, sizeof(command), "timeout 5 " OCRED_PATH " %s 2>&1; echo status=$?", options[i]);
		run(command, output, sizeof(output));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "Usage: "), options[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "status=1\n"), options[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, run(OCRED_PATH " -h 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Usage: "));
}

/* Another daemon can run at the same time in another directory */
void test_daemon_working_directory_option(void)
{
	char output[4096];

	start_sleep("id");

	/* The command prints the header even if it fails, so wait first until the daemon is ready */

	TEST_ASSERT_EQUAL_INT(0, run("rm -rf ./other && mkdir ./other && { " OCRED_PATH
				     " -v -w ./other -H ./other.sock -P ./other.pid > /dev/null 2>&1 & pid=$!; "
				     "for i in $(seq 100); do " OCRE_CLI_PATH
				     " -H ./other.sock ps > /dev/null 2>&1 && break; "
				     "sleep 0.1; done; " OCRE_CLI_PATH " -H ./other.sock ps; kill $pid; wait $pid; }",
				     output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);
	TEST_ASSERT_EQUAL_INT(0, access("./other/images", F_OK));
	TEST_ASSERT_LESS_THAN_INT(0, access("./other.sock", F_OK));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "id", NULL)));
}

/* Nobody should have to use an image to find out that all of them are refused */
void test_daemon_only_signed_images(void)
{
	static const char *const options[] = {"", "--only-signed-images"};
	char command[1024];
	char output[4096];

	for (int i = 0; i < 2; i++) {
		snprintf(command, sizeof(command),
			 "rm -rf ./signed && mkdir ./signed && { timeout 60 " OCRED_PATH
			 " -w ./signed/work -H ./signed/a.sock %s > ./signed/log 2>&1 & pid=$!; "
			 "for i in $(seq 100); do " OCRE_CLI_PATH
			 " -H ./signed/a.sock ps > /dev/null 2>&1 && break; sleep 0.1; done; "
			 "kill $pid; wait $pid; grep -c 'All images are refused. Only signed images are accepted, but "
			 "there is no key in ' ./signed/log; }",
			 options[i]);
		run(command, output, sizeof(output));
		TEST_ASSERT_EQUAL_STRING(i ? "1\n" : "0\n", output);
	}
}

/* The same containers from each address. If one of them is not possible, there is no daemon. */
void test_daemon_addresses(void)
{
	char output[4096];

	TEST_ASSERT_EQUAL_INT(
		0, run("ocred() { timeout --foreground 60 " OCRED_PATH " \"$@\" 2>&1; }; "
		       "ocre() { " OCRE_CLI_PATH " \"$@\" 2>&1; }; "
		       "rm -rf ./many && mkdir ./many && "
		       "{ exec " OCRED_PATH
		       " -w ./many/work -H ./many/a.sock -H unix://./many/b.sock -H tcp://127.0.0.1:0 "
		       "--allow-tcp-without-key 2> ./many/log > /dev/null & } && pid=$! && "
		       "for i in $(seq 100); do grep -q Warning ./many/log && break; sleep 0.1; done; "
		       "address=$(grep -o 'tcp://127[0-9.:]*' ./many/log); "
		       "ocre -H ./many/a.sock volume ls; ocre -H unix://./many/b.sock volume ls; ocre -H $address "
		       "volume ls; "
		       "ocred -w ./many/other -H ./many/c.sock -H $address --allow-tcp-without-key | sed 's/port "
		       "[0-9]*/port/'; "
		       "ls ./many; kill $pid; wait $pid; echo $?; ls ./many; ocre -H $address ps | grep -c refused",
		       output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("NAME\nNAME\nNAME\n"
				 "Failed to listen on port of '127.0.0.1': Address already in use\n"
				 "a.sock\nb.sock\nlog\nwork\n0\nlog\nwork\n1\n",
				 output);
}

/* Somebody who forgets that there is no protection should not find out later */
void test_tcp_without_key_needs_an_option(void)
{
	char output[4096];

	run("timeout 5 " OCRED_PATH
	    " -w ./no -H ./no.sock -H tcp://127.0.0.1:0 2>&1; echo $?; ls ./no ./no.sock 2>&1 | "
	    "grep -c 'No such'",
	    output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING(
		"Everybody who can reach a tcp:// address could control this daemon. Use -K KEY_FILE. If "
		"you do not want a key, use --allow-tcp-without-key\n1\n2\n",
		output);

	/* This address is only for documentation, so nobody has it. Nothing is sent there. */

	TEST_ASSERT_EQUAL_INT(1, run(OCRE_CLI_PATH " -H tcp://192.0.2.1:1 ps 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING(
		"Failed to create Ocre context: Everybody in the network could read and change what goes "
		"to 'tcp://192.0.2.1:1'. Use -K KEY_FILE. If you do not want a key, use "
		"--allow-tcp-without-key\n",
		output);
}

/* They have the same current directory. Without the option for a PID file, the working directory and the socket are
 * enough to refuse another one.
 */
void test_two_daemons_without_pid_file(void)
{
	char cwd[512];
	char command[2048];
	char output[4096];

	TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd)));

	/* Without --foreground, timeout sends each signal twice, and the second one ends the daemon immediately */

	snprintf(command, sizeof(command),
		 "rm -rf ./two && mkdir ./two && cd ./two && "
		 "ocred() { exec timeout --foreground 60 '%s/" OCRED_PATH "' \"$@\" 2>&1; }; "
		 "ocre() { '%s/" OCRE_CLI_PATH "' \"$@\" 2>&1; }; "
		 "ready() { for i in $(seq 100); do ocre -H $1 ps > /dev/null && break; sleep 0.1; done; }; "
		 "ocred -w a -H a.sock > /dev/null & a=$!; ocred -w b -H b.sock > /dev/null & b=$!; "
		 "ready a.sock; ready b.sock; "
		 "(ocred -w a -H c.sock) | grep -o 'is in use by a daemon'; "
		 "(ocred -w c -H a.sock) | grep -o 'already a daemon listening'; "
		 "ls -A; "
		 "kill $a; wait $a; echo $?; ocre -H b.sock volume ls; "
		 "kill $b; wait $b; echo $?; ls -A",
		 cwd, cwd);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("is in use by a daemon\nalready a daemon listening\n"
				 "a\na.sock\nb\nb.sock\n0\nNAME\n0\na\nb\n",
				 output);
}

void test_cli_without_daemon(void)
{
	/* They must fail, but not crash. The shell reports a crash as 128 or more, so use it to get the status. */

	const char *const commands[] = {"ps",	    "images", "image ls x", "image rm x", "load http://x/y",
					"create x", "run x",  "start x",    "wait x",	  "kill x",
					"rm x"};
	char command[256];
	char output[1024];

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		snprintf(command, sizeof(command), OCRE_CLI_PATH " -H /does/not/exist %s; echo $?", commands[i]);
		run(command, output, sizeof(output));

		/* The status can come after some output. It is the one of any other failure of the command. */

		const char *status = strrchr(output, '\n');
		TEST_ASSERT_NOT_NULL(status);
		while (status > output && status[-1] != '\n') {
			status--;
		}

		const bool starts = !strncmp(commands[i], "run", 3) || !strncmp(commands[i], "start", 5);

		TEST_ASSERT_EQUAL_INT_MESSAGE(starts ? 125 : 1, atoi(status), commands[i]);
	}
}

void test_cli_images_from_another_directory(void)
{
	char cwd[512];
	char command[1024];
	char output[4096];

	TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd)));

	snprintf(command, sizeof(command), "cd / && '%s/%s' images", cwd, OCRE_CLI_PATH);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "return0"));
}

/* (module (memory (export "memory") 1) (func (export "main") (result i32) i32.const 42)) */
static const unsigned char return42_image[] = {
	0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60, 0x00, 0x01, 0x7f, 0x03, 0x02,
	0x01, 0x00, 0x05, 0x03, 0x01, 0x00, 0x01, 0x07, 0x11, 0x02, 0x06, 0x6d, 0x65, 0x6d, 0x6f, 0x72, 0x79,
	0x02, 0x00, 0x04, 0x6d, 0x61, 0x69, 0x6e, 0x00, 0x00, 0x0a, 0x06, 0x01, 0x04, 0x00, 0x41, 0x2a, 0x0b,
};

void test_second_daemon_same_socket(void)
{
	char pid_file[80];
	snprintf(pid_file, sizeof(pid_file), "%s.2", daemon_pid_file);

	TEST_ASSERT_EQUAL_INT(1, daemon_wait(daemon_spawn(daemon_socket, pid_file)));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_second_daemon_same_pid_file(void)
{
	char socket_path[80];
	snprintf(socket_path, sizeof(socket_path), "%s.2", daemon_socket);

	TEST_ASSERT_EQUAL_INT(1, daemon_wait(daemon_spawn(socket_path, daemon_pid_file)));
	TEST_ASSERT_LESS_THAN_INT(0, access(socket_path, F_OK));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	/* The file still belongs to the first one */

	char buffer[32] = {0};
	int fd = open(daemon_pid_file, O_RDONLY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_GREATER_THAN_INT(0, read(fd, buffer, sizeof(buffer) - 1));
	close(fd);
	TEST_ASSERT_EQUAL_INT((int)daemon_pid, atoi(buffer));
}

void test_daemon_does_not_overwrite_files(void)
{
	char path[80];
	char pid_file[80];
	snprintf(path, sizeof(path), "%s.file", daemon_socket);
	snprintf(pid_file, sizeof(pid_file), "%s.2", daemon_pid_file);

	int fd = open(path, O_CREAT | O_WRONLY, 0600);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	close(fd);

	int status = daemon_wait(daemon_spawn(path, pid_file));
	int rc = unlink(path);

	TEST_ASSERT_EQUAL_INT(1, status);
	TEST_ASSERT_EQUAL_INT(0, rc);
}

/* The daemon refuses this. With the option -v, it also prints the code and the text of the error. */
#define GARBAGE_ANSWER "error malformed: This is not a message of Ocre\n"

static void send_garbage(void)
{
	char buffer[64];
	int s = raw_connect();

	TEST_ASSERT_EQUAL_INT(9, send(s, "garbage\n\n", 9, MSG_NOSIGNAL));

	while (recv(s, buffer, sizeof(buffer), 0) > 0) {
	}

	close(s);
}

static bool file_contains(const char *path, const char *text)
{
	static char content[65536];

	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}

	content[fread(content, 1, sizeof(content) - 1, f)] = '\0';
	fclose(f);

	return strstr(content, text) != NULL;
}

/* The daemon accepts connections a bit before it writes that it is started */
static bool wait_for_text(const char *path, const char *text)
{
	for (int i = 0; i < POLL_COUNT && !file_contains(path, text); i++) {
		usleep(POLL_INTERVAL_US);
	}

	return file_contains(path, text);
}

void test_daemon_log_file(void)
{
	char path[80];
	char old_path[80];
	struct stat st;
	int status;

	snprintf(path, sizeof(path), "%s.log", daemon_socket);
	snprintf(old_path, sizeof(old_path), "%s.log.1", daemon_socket);
	unlink(path);
	unlink(old_path);

	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	daemon_log_file = path;
	daemon_verbose = true;
	daemon_start();

	TEST_ASSERT_TRUE(wait_for_text(path, "Ocre daemon started"));
	TEST_ASSERT_FALSE(file_contains(path, GARBAGE_ANSWER));
	TEST_ASSERT_EQUAL_INT(0, stat(path, &st));
	TEST_ASSERT_EQUAL_HEX(0600, st.st_mode & 0777);

	/* It sleeps while the file is replaced */

	struct ocre_container *container =
		ocre_context_create_container(context, "sleep5_return0", NULL, true, NULL, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	TEST_ASSERT_EQUAL_INT(0, rename(path, old_path));

	for (int i = 0; i < 5; i++) {
		TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGHUP));
		usleep(POLL_INTERVAL_US);
	}

	for (int i = 0; i < POLL_COUNT && access(path, F_OK); i++) {
		usleep(POLL_INTERVAL_US);
	}

	send_garbage();
	TEST_ASSERT_TRUE(file_contains(path, GARBAGE_ANSWER));
	TEST_ASSERT_FALSE(file_contains(path, "Ocre daemon started"));
	TEST_ASSERT_FALSE(file_contains(old_path, GARBAGE_ANSWER));

	TEST_ASSERT_EQUAL_INT(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, status);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* If it is not possible to create the new file, the old one is still used */

	TEST_ASSERT_EQUAL_INT(0, unlink(path));
	TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0700));
	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGHUP));
	send_garbage();
	TEST_ASSERT_EQUAL_INT(0, rmdir(path));

	/* A new daemon does not erase the messages of the previous one */

	TEST_ASSERT_EQUAL_INT(0, rename(old_path, path));
	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	FILE *f = fopen(path, "a");
	TEST_ASSERT_NOT_NULL(f);
	fputs("previous daemon\n", f);
	fclose(f);

	daemon_verbose = false;
	daemon_start();
	TEST_ASSERT_TRUE(file_contains(path, "previous daemon\n"));

	/* Without the option, only the client gets the reason of a failure */

	send_garbage();
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "missing-in-the-log", NULL));
	TEST_ASSERT_FALSE(file_contains(path, GARBAGE_ANSWER));
	TEST_ASSERT_FALSE(file_contains(path, "missing-in-the-log"));
	TEST_ASSERT_EQUAL_INT(0, unlink(path));
}

void test_daemon_invalid_log_file(void)
{
	char socket_path[80];
	char pid_file[80];

	snprintf(socket_path, sizeof(socket_path), "%s.2", daemon_socket);
	snprintf(pid_file, sizeof(pid_file), "%s.2", daemon_pid_file);

	daemon_log_file = "/does-not-exist/ocre.log";
	TEST_ASSERT_EQUAL_INT(1, daemon_wait(daemon_spawn(socket_path, pid_file)));
	TEST_ASSERT_LESS_THAN_INT(0, access(socket_path, F_OK));
	TEST_ASSERT_LESS_THAN_INT(0, access(pid_file, F_OK));
}

void test_daemon_of_another_user(void)
{
	if (geteuid() != 0) {
		TEST_IGNORE_MESSAGE("Only root can create a socket of another user");
	}

	char path[80];
	int ready[2];
	snprintf(path, sizeof(path), "%s.other", daemon_socket);
	unlink(path);
	TEST_ASSERT_EQUAL_INT(0, pipe(ready));

	pid_t pid = fork();
	if (!pid) {
		/* Fails if it receives anything */

		struct sockaddr_un address;
		char buffer[1];
		int s = socket(AF_UNIX, SOCK_STREAM, 0);

		alarm(10);

		if (setuid(65534) || ocre_platform_local_address(path, &address) ||
		    bind(s, (struct sockaddr *)&address, sizeof(address)) || listen(s, 1) ||
		    write(ready[1], "", 1) != 1) {
			_exit(2);
		}

		int client = accept(s, NULL, NULL);
		_exit(client < 0 || recv(client, buffer, sizeof(buffer), 0) > 0 ? 1 : 0);
	}

	char byte;
	close(ready[1]);
	TEST_ASSERT_EQUAL_INT(1, read(ready[0], &byte, 1));
	close(ready[0]);

	const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};
	struct ocre_ipc_message answer;
	int rc = ocre_ipc_call(path, NULL, &request, NULL, NULL, &answer, NULL);
	int status = daemon_wait(pid);
	unlink(path);

	TEST_ASSERT_NOT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(0, status);
}

void test_pid_file_symbolic_link(void)
{
	char socket_path[80];
	char pid_file[80];
	char target[80];
	char content[16] = {0};

	snprintf(socket_path, sizeof(socket_path), "%s.2", daemon_socket);
	snprintf(pid_file, sizeof(pid_file), "%s.2", daemon_pid_file);
	snprintf(target, sizeof(target), "%s.target", daemon_pid_file);
	unlink(pid_file);

	int fd = open(target, O_CREAT | O_TRUNC | O_RDWR, 0600);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(9, write(fd, "important", 9));
	TEST_ASSERT_EQUAL_INT(0, symlink(target, pid_file));

	int status = daemon_wait(daemon_spawn(socket_path, pid_file));
	ssize_t len = pread(fd, content, sizeof(content) - 1, 0);

	close(fd);
	unlink(pid_file);
	unlink(target);

	TEST_ASSERT_EQUAL_INT(1, status);
	TEST_ASSERT_EQUAL_INT(9, len);
	TEST_ASSERT_EQUAL_STRING("important", content);
}

void test_daemon_without_stdio(void)
{
	char command[512];
	char output[1024];

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	snprintf(command, sizeof(command), "exec " OCRED_PATH " -H %s -P %s <&- >&- 2>&-", daemon_socket,
		 daemon_pid_file);
	TEST_ASSERT_EQUAL_INT(
		0, posix_spawn(&daemon_pid, "/bin/sh", NULL, NULL, (char *[]){"sh", "-c", command, NULL}, environ));

	for (int i = 0; i < POLL_COUNT && access(daemon_socket, F_OK); i++) {
		usleep(POLL_INTERVAL_US);
	}

	/* It must not have opened its own files there */

	for (int i = 0; i < 3; i++) {
		char target[128] = {0};
		snprintf(command, sizeof(command), "/proc/%d/fd/%d", (int)daemon_pid, i);
		TEST_ASSERT_GREATER_THAN_INT(0, readlink(command, target, sizeof(target) - 1));
		TEST_ASSERT_EQUAL_STRING("/dev/null", target);
	}

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run return0", output, sizeof(output)));
}

/* As in "ocred &" followed by "ocre run", typed in the same terminal */
void test_background_daemon_same_terminal(void)
{
	char command[1024];
	char output[4096] = {0};
	size_t len = 0;
	int terminal;

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	snprintf(command, sizeof(command),
		 "set -m; " OCRED_PATH " -H %s -P %s & "
		 "while ! " OCRE_CLI_PATH " ps > /dev/null 2>&1; do sleep 0.1; done; "
		 "echo ready; " OCRE_CLI_PATH " run cat; echo exit=$?; kill %%1; wait %%1; echo daemon=$?",
		 daemon_socket, daemon_pid_file);

	pid_t pid = forkpty(&terminal, NULL, NULL, NULL);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		struct termios attributes;

		/* Without the echo, what we type is only in the output if the container gets it. The echo could also be
		 * mixed with the messages of the daemon.
		 */

		if (tcgetattr(STDIN_FILENO, &attributes)) {
			_exit(126);
		}

		attributes.c_lflag &= ~ECHO;

		if (tcsetattr(STDIN_FILENO, TCSANOW, &attributes)) {
			_exit(126);
		}

		alarm(20);
		execl("/bin/sh", "sh", "-c", command, NULL);
		_exit(127);
	}

	bool typed = false;
	ssize_t n;

	while (len < sizeof(output) - 1 && (n = read(terminal, output + len, sizeof(output) - 1 - len)) > 0) {
		len += n;
		output[len] = '\0';

		if (!typed && strstr(output, "ready")) {
			/* The end of the file is Ctrl-D */

			TEST_ASSERT_EQUAL_INT(7, write(terminal, "typed\n\004", 7));
			typed = true;
		}
	}

	close(terminal);

	const int status = daemon_wait(pid);

	daemon_start();

	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "typed"), output);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "exit=0"), output);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "daemon=0"), output);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, status, output);
}

void test_image_is_not_a_file(void)
{
	/* If the daemon tried to open it, it would block, and also all the other clients */

	const char *path = "./src/ocre/var/lib/ocre/images/fifo";
	unlink(path);
	TEST_ASSERT_EQUAL_INT(0, mkfifo(path, 0600));

	int s = raw_request("ocre 1 create\nimage=fifo\n\n");

	struct pollfd pfd = {.fd = s, .events = POLLIN};
	int answered = poll(&pfd, 1, 5000);
	unlink(path);

	TEST_ASSERT_EQUAL_INT(1, answered);
	assert_error(s, OCRE_IPC_ERROR_NOT_FOUND);
}

#define OCRE_CLI OCRE_CLI_PATH
#include "../attach.h"

/* Read from a pipe until one of these texts arrives, or until its end if they are NULL */
static void expect_from(int fd, const char *text, const char *other)
{
	char output[1024];
	size_t len = 0;
	struct pollfd pfd = {.fd = fd, .events = POLLIN};

	for (;;) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, ATTACH_TIMEOUT_MS), text ? text : "no end");

		ssize_t n = read(fd, output + len, sizeof(output) - 1 - len);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, n);
		len += n;
		output[len] = '\0';

		if (!n || (text && (strstr(output, text) || strstr(output, other)))) {
			TEST_ASSERT_EQUAL_MESSAGE(text != NULL, n > 0, output);
			return;
		}
	}
}

/* A client in another language, which does not even have a terminal, but says that a user types */
void test_attach_protocol(void)
{
	int input[2], output[2];
	struct ocre_ipc_message answer;
	static const char request[] = "ocre 1 attach\nid=id\nterminal=1\nkeys=q,ctrl-w\n\n";

	attach_run(OCRE_CLI " run -d -i -n id cat", "id\n");

	for (int i = 0; i < 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, pipe2(input, O_CLOEXEC));
		TEST_ASSERT_EQUAL_INT(0, pipe2(output, O_CLOEXEC));

		const int fds[] = {input[0], output[1], output[1]};
		int s = raw_connect();

		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(s, request, sizeof(request) - 1, fds, 3));
		close(input[0]);
		close(output[1]);

		TEST_ASSERT_EQUAL_INT(6, write(input[1], "hello\n", 6));

		/* The echo is usually first. Check terminal_expect_echo(). */

		expect_from(output[0], "hello\r\nhello\n", "hello\nhello\r\n");

		if (i == 0) {
			/* Leave with the keys */

			TEST_ASSERT_EQUAL_INT(2, write(input[1], "q\027", 2));
			answer = raw_answer(s);
			TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
			TEST_ASSERT_EQUAL_STRING("1", ocre_ipc_get(&answer, "left"));
			ocre_ipc_clear(&answer);
			assert_running();
		} else if (i == 1) {
			/* Without saying anything. Then nobody uses our files anymore. */

			close(s);
			expect_from(output[0], NULL, NULL);
			assert_running();
		} else {
			TEST_ASSERT_EQUAL_INT(1, write(input[1], "\003", 1));
			answer = raw_answer(s);
			TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);
			TEST_ASSERT_NULL(ocre_ipc_get(&answer, "left"));
			ocre_ipc_clear(&answer);
		}

		close(input[1]);
		close(output[0]);
	}

	attach_run("timeout 5 " OCRE_CLI " wait id", "137\n");
}

/* The daemon is blocked, because nobody reads what the container writes. It still sees that the client is gone. */
void test_attach_client_gone_while_writing(void)
{
	int output[2];
	static const char request[] = "ocre 1 attach\nid=id\n\n";

	/* Slowly, so that nothing is lost on the way to our pipe */

	attach_run("((for i in $(seq 100); do seq 1000 1999; sleep 0.1; done) | " OCRE_CLI
		   " run -n id cat > /dev/null 2>&1 &) ; sleep 1",
		   "");
	TEST_ASSERT_EQUAL_INT(0, pipe2(output, O_CLOEXEC));

	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	int s = raw_connect();
	const int fds[] = {null_fd, output[1], output[1]};

	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(s, request, sizeof(request) - 1, fds, 3));
	close(null_fd);
	close(output[1]);

	/* This is more than what fits */

	usleep(4000000);
	close(s);

	/* What fits in the pipe, and then the end */

	size_t total = 0;
	ssize_t n;
	char data[4096];
	struct pollfd pfd = {.fd = output[0], .events = POLLIN};

	usleep(500000);
	while (poll(&pfd, 1, 1000) == 1 && (n = read(output[0], data, sizeof(data))) > 0) {
		total += n;
	}

	TEST_ASSERT_EQUAL_INT(0, n);
	TEST_ASSERT_GREATER_THAN_size_t(0, total);
	close(output[0]);
	attach_run(OCRE_CLI " kill id > /dev/null", "");
}

/* Wait until the container has started at least this many times. It writes a line in each one. */
static bool wait_for_runs(int count)
{
	char output[1024];

	for (int i = 0; i < POLL_COUNT; i++) {
		/* Not with "ocre logs", because there is not always a daemon. There is also binary data in the file. */

		TEST_ASSERT_EQUAL_INT(
			0, run("grep -a -o marker " WORKDIR "/containers/id/log | wc -l", output, sizeof(output)));
		if (atoi(output) >= count) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

void test_restart_policy(void)
{
	int status;
	char output[1024];
	char command[256];

	snprintf(command, sizeof(command), OCRE_CLI_PATH " run -d -n id --restart unless-stopped print_args marker");
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_runs(3));

	/* The containers start again even if there is no daemon */

	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGKILL));
	TEST_ASSERT_EQUAL_INT(daemon_pid, waitpid(daemon_pid, &status, 0));
	TEST_ASSERT_TRUE(wait_for_runs(5));

	/* The next daemon can stop them */

	daemon_start();
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_NOT_EQUAL_INT(0, access(WORKDIR "/containers/id/restart", F_OK));

	/* When the daemon is stopped, nothing starts again, but it is known that the user wants it */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_runs(3));
	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	TEST_ASSERT_EQUAL_INT(0, run("wc -c < " WORKDIR "/containers/id/restart", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, atoi(output));

	/* The log does not grow anymore */

	TEST_ASSERT_EQUAL_INT(0, run("wc -c < " WORKDIR "/containers/id/log", output, sizeof(output)));

	int size = atoi(output);

	TEST_ASSERT_GREATER_THAN_INT(0, size);
	usleep(2500000);
	TEST_ASSERT_EQUAL_INT(0, run("wc -c < " WORKDIR "/containers/id/log", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(size, atoi(output));

	/* The next daemon starts them, and adds the output to the log */

	TEST_ASSERT_EQUAL_INT(0,
			      run("grep -a -o marker " WORKDIR "/containers/id/log | wc -l", output, sizeof(output)));
	int runs = atoi(output);

	daemon_start();
	TEST_ASSERT_TRUE(wait_for_runs(runs + 3));

	/* But not if the user has stopped them */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	daemon_start();
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_CLI_PATH " kill id 2> /dev/null", output, sizeof(output)));
}

/* The daemon has to serve its clients anyway */
void test_boot_fails(void)
{
	char output[1024];
	char digest[65];
	char layer[sizeof(WORKDIR "/images/layers/") + sizeof(digest)];

	/* The same program with something at its end, so that it has its own file */

	uint8_t program[sizeof(sleep_wasm) + 4];

	memcpy(program, sleep_wasm, sizeof(sleep_wasm));
	memcpy(program + sizeof(sleep_wasm), "\0\2\1x", 4);
	write_image(context, "lost", program, sizeof(program));
	get_digest(digest, NULL, program, sizeof(program));
	snprintf(layer, sizeof(layer), "%s/images/layers/%s", WORKDIR, digest);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run -d -n missing --restart always lost", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(
		0, run(OCRE_CLI_PATH " run -d -n other --restart always " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, rename(layer, WORKDIR "/moved"));

	TEST_ASSERT_EQUAL_INT(0, kill(daemon_pid, SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	daemon_start();

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "other", NULL)));

	/* It tries again until the image is there, and tells why in the log */

	usleep(500000);
	TEST_ASSERT_EQUAL_INT(
		0, run(OCRE_CLI_PATH " logs missing 2>&1 | grep -c \"Image 'lost\"", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, rename(WORKDIR "/moved", layer));
	wait_for_status("missing", OCRE_CONTAINER_STATUS_RUNNING);
}

void test_daemon_restart_after_crash(void)
{
	int status = -1;
	char output[1024];

	/* The containers do not notice */

	struct ocre_container *running = start_sleep("running");
	struct ocre_container *stopped =
		ocre_context_create_container(context, "return1", "stopped", false, NULL, NULL);
	TEST_ASSERT_NOT_NULL(stopped);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(stopped, NULL));
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "created", false, NULL, NULL));

	/* Its client is not waiting for the daemon, but for the container */

	const pid_t supervisor = get_supervisor("running");

	TEST_ASSERT_TRUE(wait_until_idle(supervisor, 0));

	const int files = count_open_files(supervisor);
	pid_t waiter = spawn_cli((char *[]){OCRE_CLI_PATH, "wait", "running", NULL});

	TEST_ASSERT_TRUE_MESSAGE(wait_until_idle(supervisor, files + 1), "It does not wait");
	kill(daemon_pid, SIGKILL);
	TEST_ASSERT_EQUAL_INT(-1, daemon_wait(daemon_pid));

	/* The socket and the PID file are still there */

	TEST_ASSERT_EQUAL_INT(0, access(daemon_socket, F_OK));
	TEST_ASSERT_EQUAL_INT(0, access(daemon_pid_file, F_OK));

	daemon_start();

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n"
				 "running\tRUNNING\t" SLEEP_IMAGE "\n"
				 "stopped\tEXITED\treturn1\n"
				 "created\tCREATED\treturn0\n",
				 output);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(stopped, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(1, 0), status);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(running, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(running, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(waiter));
}

void test_containers_are_kept(void)
{
	char output[1024];

	/* If the daemon is stopped, it kills them. With --rm they are also removed. */

	start_sleep("id");
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run -d --rm -n rm " SLEEP_IMAGE, output, sizeof(output)));

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	daemon_start();

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\nid\tSTOPPED\t" SLEEP_IMAGE "\n", output);

	/* And they can be started again */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " start id", output, sizeof(output)));
	wait_for_status("id", OCRE_CONTAINER_STATUS_RUNNING);
}

/* Somebody has removed their directory while the daemon was running. This is not a reason to wait at the end. */
void test_end_without_containers(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run("rm -r " WORKDIR "/containers", output, sizeof(output)));

	/* This waits for a shorter time than the daemon does if there are containers that do not end */

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	daemon_start();
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_leftovers_are_removed(void)
{
	/* A crash can leave the directory of a container that was not completely created or removed */

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "id", false, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/new", 0700));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/new/rootfs", 0700));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/.removed-7", 0700));

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	daemon_start();

	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
	TEST_ASSERT_NOT_NULL(ocre_context_get_container_by_id(context, "id", NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, access(WORKDIR "/containers/.removed-7", F_OK));

	/* The name can be used again */

	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "return0", "new", false, NULL, NULL));
}

void test_socket_permissions(void)
{
	struct stat st;

	TEST_ASSERT_EQUAL_INT(0, stat(daemon_socket, &st));
	TEST_ASSERT_EQUAL_HEX32(0600, st.st_mode & 0777);
	TEST_ASSERT_EQUAL_INT(geteuid(), st.st_uid);
}

/* Connect as another user. Returns 0, or the error number. */
static int connect_as(uid_t user, gid_t group)
{
	int status;

	pid_t pid = fork();
	if (!pid) {
		if (setgroups(1, &group) || setgid(user) || setuid(user)) {
			_exit(255);
		}

		_exit(ocre_platform_local_connect(daemon_socket) < 0 ? errno : 0);
	}

	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));

	return WEXITSTATUS(status);
}

void test_socket_of_a_group(void)
{
	char command[512];
	char output[1024];
	struct stat st;
	const struct group *group = getgrnam("daemon");

	if (geteuid() != 0 || !group) {
		TEST_IGNORE_MESSAGE("Only root can use another group");
	}

	const gid_t gid = group->gr_gid;

	/* Without the option, there is no group */

	TEST_ASSERT_EQUAL_INT(EACCES, connect_as(65001, gid));

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	char *const argv[] = {OCRED_PATH, "-H", daemon_socket, "-P", daemon_pid_file, "-G", "daemon", NULL};
	TEST_ASSERT_EQUAL_INT(0, posix_spawn(&daemon_pid, OCRED_PATH, NULL, NULL, argv, environ));

	int s = -1;
	for (int i = 0; i < POLL_COUNT && (s = ocre_platform_local_connect(daemon_socket)) < 0; i++) {
		usleep(POLL_INTERVAL_US);
	}
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);
	close(s);

	TEST_ASSERT_EQUAL_INT(0, stat(daemon_socket, &st));
	TEST_ASSERT_EQUAL_HEX32(0660, st.st_mode & 0777);
	TEST_ASSERT_EQUAL_INT(gid, st.st_gid);

	TEST_ASSERT_EQUAL_INT(0, connect_as(65001, gid));
	TEST_ASSERT_EQUAL_INT(EACCES, connect_as(65001, 65001));

	/* The control sockets of the containers are only for the daemon */

	start_sleep("id");
	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_EQUAL_HEX32(0600, st.st_mode & 0777);

	/* It does not start with less protection than what was asked for */

	snprintf(command, sizeof(command), "timeout 5 " OCRED_PATH " -H %s.2 -w ./group -G no-such-group 2>&1",
		 daemon_socket);
	TEST_ASSERT_EQUAL_INT(1, run(command, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("There is no group 'no-such-group'\n", output);
}

void test_terminate_while_running(void)
{
	int fds[2];
	TEST_ASSERT_EQUAL_INT(0, pipe(fds));

	start_sleep("timer");

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", "stdin", true, &(const struct ocre_container_args){.stdin_fd = fds[0]}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	pid_t cli = spawn_cli((char *[]){OCRE_CLI_PATH, "run", "-n", "sleep", "sleep5_return0", NULL});

	wait_for_status("timer", OCRE_CONTAINER_STATUS_RUNNING);
	wait_for_status("stdin", OCRE_CONTAINER_STATUS_RUNNING);
	wait_for_status("sleep", OCRE_CONTAINER_STATUS_RUNNING);

	/* The foreground client must be released as well */

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, daemon_wait(cli));
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	/* tearDown() needs one */

	daemon_start();

	close(fds[0]);
	close(fds[1]);
}

void test_cli_auto_remove(void)
{
	int status;
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run --rm print_args --rm", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=--rm\n"));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " create --rm -n id return1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(1, run(OCRE_CLI_PATH " start id", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " run -d --rm -n id " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* If someone is already waiting, it gets the exit code */

	const pid_t killer = fork_until_client_waits("id");

	if (!killer) {
		execl("/bin/sh", "sh", "-c", OCRE_CLI_PATH " kill id > /dev/null", NULL);
		_exit(127);
	}

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
	TEST_ASSERT_EQUAL_INT(killer, waitpid(killer, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_CLI_PATH " run --unknown return0 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Invalid option '--unknown'"));
}

void test_auto_remove_exit_code(void)
{
	int status;
	int in[2];
	int out[2];

	/* It fails as soon as there is something to be written, because nobody reads the output */

	TEST_ASSERT_EQUAL_INT(0, pipe2(in, O_CLOEXEC));
	TEST_ASSERT_EQUAL_INT(0, pipe2(out, O_CLOEXEC));
	close(out[0]);

	struct ocre_container *container = ocre_context_create_container(
		context, "cat", "id", true,
		&(const struct ocre_container_args){.auto_remove = true, .stdin_fd = in[0], .stdout_fd = out[1]}, NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	pid_t pid = fork_until_client_waits("id");
	if (!pid) {
		_exit(write(in[1], "x", 1) != 1);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);

	close(in[0]);
	close(in[1]);
	close(out[1]);
}

void test_auto_remove_short_containers(void)
{
	/* These can exit before anybody notices that they have started */

	for (int i = 0; i < 50; i++) {
		struct ocre_container *container =
			ocre_context_create_container(context, "return0", "id", i % 2,
						      &(const struct ocre_container_args){.auto_remove = true}, NULL);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

		for (int j = 0; j < POLL_COUNT && ocre_context_get_container_count(context); j++) {
			usleep(1000);
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	}
}

/* The unfinished files of an image that somebody loads */
static bool is_loading(void)
{
	bool found = false;
	const struct dirent *entry;
	DIR *dir = opendir(WORKDIR "/images");

	TEST_ASSERT_NOT_NULL(dir);

	while (!found && (entry = readdir(dir))) {
		found = !strncmp(entry->d_name, ".load-", 6);
	}

	closedir(dir);

	return found;
}

static void wait_for_loading(bool expected)
{
	for (int i = 0; i < POLL_COUNT && is_loading() != expected; i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_EQUAL_INT(expected, is_loading());
}

/* The file of an image, for the web server. Free it. */
static uint8_t *make_image_file(size_t *size)
{
	FILE *f = tmpfile();
	TEST_ASSERT_NOT_NULL(f);
	write_image_file(fileno(f), sleep_wasm, sizeof(sleep_wasm));
	*size = lseek(fileno(f), 0, SEEK_CUR);

	uint8_t *data = malloc(*size);
	TEST_ASSERT_NOT_NULL(data);
	TEST_ASSERT_EQUAL_INT(*size, pread(fileno(f), data, *size, 0));
	fclose(f);

	return data;
}

/* The daemon downloads the images, and not the client */
void test_download(void)
{
	size_t size;
	char command[256];
	char output[1024];
	uint8_t *data = make_image_file(&size);
	const int port = http_server_start(data, size);

	/* The files of the client do not matter. Also without anywhere to write the messages to. */

	snprintf(command, sizeof(command), "http://127.0.0.1:%d/file", port);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_download_image(context, command, "downloaded", -1, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_CLI_PATH " image ls downloaded", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_download_image(context, command, "downloaded", -1, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "downloaded", NULL));
	TEST_ASSERT_EQUAL_INT(-1, ocre_context_download_image(context, command, "../downloaded", -1, NULL, NULL));

	/* If the client is interrupted, nothing is left */

	snprintf(command, sizeof(command), "http://127.0.0.1:%d/stall", port);
	TEST_ASSERT_FALSE(is_loading());
	pid_t cli = spawn_cli((char *[]){OCRE_CLI_PATH, "load", "-t", "downloaded", command, NULL});
	wait_for_loading(true);
	kill(cli, SIGINT);
	TEST_ASSERT_LESS_THAN_INT(0, daemon_wait(cli));
	wait_for_loading(false);
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_CLI_PATH " image ls downloaded 2>&1", output, sizeof(output)));

	/* The user still gets the reason */

	snprintf(command, sizeof(command), OCRE_CLI_PATH " load http://127.0.0.1:%d/missing 2>&1", port);
	TEST_ASSERT_NOT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("Failed to load image: The server answered with the status 404\n", output);

	http_server_stop();
	free(data);
}

/* The process of a container is a child of the one that has started it, until this one ends. So a single child of the
 * daemon can also be the other one. But only the one of a container has its own session.
 */
static bool has_only_container(void)
{
	char command[64];
	char output[256];
	int pid = 0;
	int session = 0;
	int next = 0;

	snprintf(command, sizeof(command), "ps -o pid=,sid= --ppid %d", (int)daemon_pid);
	run(command, output, sizeof(output));

	return sscanf(output, "%d %d %d", &pid, &session, &next) == 2 && pid == session;
}

/* A terminal that is full, except for a few bytes. Its other end is the first one. */
static void open_full_terminal(int fds[2])
{
	char data[1024];
	struct pollfd pfd = {.events = POLLOUT};

	memset(data, 'x', sizeof(data));
	TEST_ASSERT_EQUAL_INT(0, openpty(&fds[0], &fds[1], NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, fcntl(fds[1], F_SETFL, O_RDWR | O_NONBLOCK));

	while (write(fds[1], data, sizeof(data)) > 0) {
	}

	TEST_ASSERT_EQUAL_INT(0, fcntl(fds[1], F_SETFL, O_RDWR));
	pfd.fd = fds[1];

	while (!poll(&pfd, 1, 20)) {
		TEST_ASSERT_EQUAL_INT(1, read(fds[0], data, 1));
	}
}

/* The daemon writes the logs. If the client is gone, it must not continue forever. */
void test_logs_client_gone(void)
{
	char output[16];

	start_sleep("id");

	/* The processes of the earlier commands can still be ending. Then only the one of the container is left. */

	const int children = 1;

	for (int i = 0; i < POLL_COUNT && !has_only_container(); i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_TRUE(has_only_container());

	/* While there is nothing new, and while nobody reads what there is, from a pipe and from a terminal */

	for (int i = 0; i < 3; i++) {
		int fds[2];

		if (i == 2) {
			open_full_terminal(fds);
			TEST_ASSERT_EQUAL_INT(0,
					      run("{ printf '\\1\\0\\0\\0\\0\\20\\0\\0'; printf %4096s; } >> " WORKDIR
						  "/containers/id/log",
						  output, sizeof(output)));
		} else {
			TEST_ASSERT_EQUAL_INT(0, pipe2(fds, O_CLOEXEC));
		}

		if (i == 1) {
			TEST_ASSERT_EQUAL_INT(0, fcntl(fds[1], F_SETFL, O_NONBLOCK));
			while (write(fds[1], "x", 1) == 1) {
			}
			TEST_ASSERT_EQUAL_INT(0, fcntl(fds[1], F_SETFL, 0));
			TEST_ASSERT_EQUAL_INT(0, run("printf '\\1\\0\\0\\0\\2\\0\\0\\0hi' >> " WORKDIR
						     "/containers/id/log",
						     output, sizeof(output)));
		}

		posix_spawn_file_actions_t actions;
		pid_t pid;

		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
		TEST_ASSERT_EQUAL_INT(0, posix_spawn(&pid, OCRE_CLI_PATH, &actions, NULL,
						     (char *[]){OCRE_CLI_PATH, "logs", "-f", "id", NULL}, environ));
		posix_spawn_file_actions_destroy(&actions);

		for (int j = 0; j < POLL_COUNT && count_daemon_children() == children; j++) {
			usleep(POLL_INTERVAL_US);
		}

		usleep(300000);
		TEST_ASSERT_EQUAL_INT(children + 1, count_daemon_children());

		kill(pid, SIGKILL);
		daemon_wait(pid);

		for (int j = 0; j < POLL_COUNT && count_daemon_children() != children; j++) {
			usleep(POLL_INTERVAL_US);
		}

		TEST_ASSERT_EQUAL_INT(children, count_daemon_children());
		close(fds[0]);
		close(fds[1]);
	}
}

/* The same for who is attached. A terminal is worse than a pipe, because it takes a part of what is written. */
void test_attach_client_gone_with_a_full_terminal(void)
{
	int terminals[3][2];
	int sockets[3];
	static const char request[] = "ocre 1 attach\nid=id\n\n";

	attach_run("(while sleep 0.02 && seq 1000 1999; do :; done | " OCRE_CLI " run -n id cat > /dev/null 2>&1 &)",
		   "");
	wait_for_status("id", OCRE_CONTAINER_STATUS_RUNNING);

	/* The processes of the commands before this can still be ending. Then only the one for "ocre run" is left. */

	const int children = 1;

	for (int i = 0; i < POLL_COUNT && count_daemon_children() != children; i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_EQUAL_INT(children, count_daemon_children());

	for (int i = 0; i < 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, openpty(&terminals[i][0], &terminals[i][1], NULL, NULL, NULL));
		sockets[i] = raw_connect();
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(
						 sockets[i], request, sizeof(request) - 1,
						 (const int[]){terminals[i][1], terminals[i][1], terminals[i][1]}, 3));
	}

	usleep(3000000);
	TEST_ASSERT_EQUAL_INT(children + 3, count_daemon_children());

	for (int i = 0; i < 3; i++) {
		close(sockets[i]);
	}

	for (int i = 0; i < POLL_COUNT && count_daemon_children() != children; i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_EQUAL_INT(children, count_daemon_children());

	for (int i = 0; i < 3; i++) {
		close(terminals[i][0]);
		close(terminals[i][1]);
	}

	attach_run(OCRE_CLI " kill id > /dev/null", "");
}

/* A download writes the progress, and there is no space for it */
void test_download_client_gone_with_a_full_terminal(void)
{
	int fds[2];
	char request[128];
	size_t size;
	uint8_t *data = make_image_file(&size);
	const int port = http_server_start(data, size);
	struct pollfd pfd = {.events = POLLOUT};

	open_full_terminal(fds);
	pfd.fd = fds[1];

	while (poll(&pfd, 1, 0) == 1) {
		TEST_ASSERT_EQUAL_INT(1, write(fds[1], "x", 1));
	}

	snprintf(request, sizeof(request), "ocre 1 load\nname=downloaded\nurl=http://127.0.0.1:%d/stall\n\n", port);
	int s = raw_connect();
	TEST_ASSERT_EQUAL_INT(
		0, ocre_platform_local_send(s, request, strlen(request), (const int[]){fds[1], fds[1], fds[1]}, 3));

	wait_for_loading(true);
	usleep(1500000);
	TEST_ASSERT_TRUE(is_loading());
	close(s);

	for (int i = 0; i < POLL_COUNT && count_daemon_children(); i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_EQUAL_INT(0, count_daemon_children());
	wait_for_loading(false);
	http_server_stop();
	free(data);
	close(fds[0]);
	close(fds[1]);
}

/* Start a daemon that is not root, as in the packages, instead of the one of the test. The other user must be able to
 * use its working directory.
 */
static void start_daemon_without_permissions(const char *workdir)
{
	char command[512];
	char output[1024];

	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));

	snprintf(command, sizeof(command),
		 "rm -rf %s && mkdir -p %s && cp -r " WORKDIR "/images %s && "
		 "if [ $(id -u) = 0 ]; then chown -R 65534:65534 %s; fi",
		 workdir, workdir, workdir, workdir);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), output);

	daemon_pid = fork();
	if (!daemon_pid) {
		/* It cannot write the data of the coverage where the others are */

		setenv("GCOV_PREFIX", workdir, 1);

		/* Who starts it can have blocked any signal */

		sigset_t signals;
		sigfillset(&signals);
		sigprocmask(SIG_SETMASK, &signals, NULL);

		if (geteuid() || (!setgroups(0, NULL) && !setgid(65534) && !setuid(65534))) {
			execl(OCRED_PATH, OCRED_PATH, "-H", daemon_socket, "-P", daemon_pid_file, "-w", workdir, NULL);
		}

		_exit(127);
	}

	int s = -1;
	for (int i = 0; i < POLL_COUNT && (s = ocre_platform_local_connect(daemon_socket)) < 0; i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);
	close(s);
}

/* Read exactly this. Other output or an early end is an error. */
static void expect_exactly(int s, const char *text)
{
	static char buffer[4096];
	size_t len = 0;

	TEST_ASSERT_LESS_THAN_size_t(sizeof(buffer), strlen(text));

	while (len < strlen(text)) {
		ssize_t n = recv(s, buffer + len, strlen(text) - len, 0);

		if (n <= 0) {
			break;
		}

		len += n;
	}

	buffer[len] = '\0';
	TEST_ASSERT_EQUAL_STRING(text, buffer);
}

/* Read the outputs until the answer. They can come in any number of blocks. Returns the answer. */
static struct ocre_ipc_message read_streams(FILE *f, char output[3][4096])
{
	char line[128];
	char text[1024] = "";
	size_t lens[3] = {0};
	struct ocre_ipc_message answer;

	while (fgets(line, sizeof(line), f) && strncmp(line, "ocre ", 5)) {
		int stream;
		size_t size;

		if (sscanf(line, "data %d %zu", &stream, &size) == 2) {
			TEST_ASSERT_TRUE(stream == 1 || stream == 2);
			TEST_ASSERT_LESS_THAN_size_t(4096, lens[stream] + size);
			TEST_ASSERT_EQUAL_size_t(size, fread(output[stream] + lens[stream], 1, size, f));
			lens[stream] += size;
			output[stream][lens[stream]] = '\0';
		}
	}

	do {
		strcat(text, line);
	} while (strcmp(line, "\n") && fgets(line, sizeof(line), f));

	ocre_ipc_decode(text, strlen(text), true, &answer);

	return answer;
}

static void check_streams(const char *text, const char *after, const char *out, const char *exit_code)
{
	static char output[3][4096];
	int s = raw_request(text);
	FILE *f = fdopen(s, "r+");

	memset(output, 0, sizeof(output));
	TEST_ASSERT_NOT_NULL(f);
	expect_exactly(s, "ocre 1 ok\n\n");
	TEST_ASSERT_EQUAL_INT(strlen(after), send(s, after, strlen(after), 0));

	struct ocre_ipc_message answer = read_streams(f, output);

	TEST_ASSERT_EQUAL_MESSAGE(OCRE_IPC_OK, answer.error, ocre_ipc_get(&answer, "message"));
	TEST_ASSERT_EQUAL_STRING(out, output[1]);

	if (exit_code) {
		TEST_ASSERT_EQUAL_STRING(exit_code, ocre_ipc_get(&answer, "exit_code"));
	} else {
		TEST_ASSERT_NULL(ocre_ipc_get(&answer, "exit_code"));
	}

	ocre_ipc_clear(&answer);
	fclose(f);
}

/* The same as with files, but in the connection */
void test_streams_in_the_connection(void)
{
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, "cat", "cat", false, NULL, NULL));
	check_streams("ocre 1 start\nid=cat\nstreams=inside\n\n",
		      "more 1 1000\nmore 2 1000\ndata 0 6\nhello\ndata 0 5\nworldend 0\n", "hello\nworld", "0");
	check_streams("ocre 1 start\nid=cat\nstreams=inside\nterminal_stdout=1\nterminal_stderr=1\n\n",
		      "more 1 1000\nmore 2 1000\ndata 0 4\na\nb\nend 0\n", "a\nb\n", "0");
	check_streams("ocre 1 logs\nid=cat\nstreams=inside\n\n", "more 1 1000\nmore 2 1000\n", "a\nb\n", NULL);

	/* The request is accepted, but it fails. The reason comes at the end. */

	char output[3][4096] = {{0}};
	int s = raw_request("ocre 1 start\nid=does-not-exist\nstreams=inside\n\n");
	FILE *f = fdopen(s, "r+");

	TEST_ASSERT_NOT_NULL(f);
	expect_exactly(s, "ocre 1 ok\n\n");
	TEST_ASSERT_EQUAL_INT(24, send(s, "more 1 1000\nmore 2 1000\n", 24, 0));

	struct ocre_ipc_message answer = read_streams(f, output);

	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_NOT_FOUND, answer.error);
	ocre_ipc_clear(&answer);
	fclose(f);

	/* These never begin */

	assert_refused("ocre 1 start\nid=cat\nstreams=inside\ndirect_stdin=1\n\n", OCRE_IPC_ERROR_MALFORMED,
		       "A container cannot use the files of a client itself if they are in the connection");

	static const char text[] = "ocre 1 start\nid=cat\nstreams=inside\n\n";

	s = raw_connect();
	send_with_fds(s, text, strlen(text), 3);

	answer = raw_answer(s);
	TEST_ASSERT_EQUAL(OCRE_IPC_ERROR_MALFORMED, answer.error);
	TEST_ASSERT_EQUAL_STRING("There are files, but the streams are in the connection",
				 ocre_ipc_get(&answer, "message"));
	ocre_ipc_clear(&answer);
}

/* As with files: nobody waits for the container anymore */
void test_streams_client_gone(void)
{
	TEST_ASSERT_NOT_NULL(ocre_context_create_container(context, SLEEP_IMAGE, "gone", false, NULL, NULL));

	int s = raw_request("ocre 1 start\nid=gone\nstreams=inside\n\n");

	wait_for_status("gone", OCRE_CONTAINER_STATUS_RUNNING);
	close(s);
	wait_for_status("gone", OCRE_CONTAINER_STATUS_STOPPED);

	/* With "keep", it goes on */

	s = raw_request("ocre 1 start\nid=gone\nkeep=1\nstreams=inside\n\n");
	wait_for_status("gone", OCRE_CONTAINER_STATUS_RUNNING);
	close(s);

	/* The processes of the client end, so the daemon has seen that it is gone */

	for (int i = 0; i < POLL_COUNT && !has_only_container(); i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_TRUE(has_only_container());
	wait_for_status("gone", OCRE_CONTAINER_STATUS_RUNNING);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(ocre_context_get_container_by_id(context, "gone", NULL), NULL));
	wait_for_status("gone", OCRE_CONTAINER_STATUS_STOPPED);
}

static void assert_ok(int s, const char *name, const char *value)
{
	struct ocre_ipc_message answer = raw_answer(s);

	TEST_ASSERT_EQUAL(OCRE_IPC_OK, answer.error);

	if (name) {
		TEST_ASSERT_EQUAL_STRING(value, ocre_ipc_get(&answer, name));
	}

	ocre_ipc_clear(&answer);
}

/* For example, the terminal of a connection with SSH that is lost. The container has to wait, but not who wants to know
 * about it, or to end it. The daemon cannot trust the client to give it files that do not block.
 */
void test_output_that_nobody_reads(void)
{
	char workdir[64];
	char command[80];
	char output[16];
	static const char start[] = "ocre 1 start\nid=id\n\n";
	const int zero_fd = open("/dev/zero", O_RDONLY | O_CLOEXEC);

	snprintf(workdir, sizeof(workdir), "/tmp/ocre-test-%d.work", (int)getpid());
	start_daemon_without_permissions(workdir);

	for (int i = 0; i < 3; i++) {
		int fds[2];

		if (i < 2) {
			/* Only root can open this terminal again */

			TEST_ASSERT_EQUAL_INT(0, openpty(&fds[0], &fds[1], NULL, NULL, NULL));
			TEST_ASSERT_EQUAL_INT(0, fchmod(fds[1], 0));
		} else {
			TEST_ASSERT_EQUAL_INT(0, pipe(fds));
		}

		const int flags = fcntl(fds[1], F_GETFL);

		/* With this argument, it writes to the standard error */

		assert_ok(raw_request(i == 1 ? "ocre 1 create\nid=id\nimage=cat\narg=-e\n\n"
					     : "ocre 1 create\nid=id\nimage=cat\n\n"),
			  "id", "id");

		const int started = raw_connect();
		TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(started, start, sizeof(start) - 1,
								  (const int[]){zero_fd, fds[1], fds[1]}, 3));

		/* Until there is some output, and then until there is no space left */

		struct pollfd pfd = {.fd = fds[0], .events = POLLIN};
		TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 10000));
		usleep(500000);

		assert_ok(raw_request("ocre 1 containers\n\n"), "status", "running");

		const int waiting = raw_request("ocre 1 wait\nid=id\n\n");
		assert_ok(raw_request("ocre 1 stop\nid=id\n\n"), NULL, NULL);
		usleep(200000);
		assert_ok(raw_request("ocre 1 kill\nid=id\n\n"), NULL, NULL);
		assert_ok(waiting, "exit_code", NULL);
		assert_ok(started, "exit_code", NULL);
		assert_ok(raw_request("ocre 1 remove\nid=id\n\n"), NULL, NULL);

		/* The user shares the flags with the daemon */

		TEST_ASSERT_EQUAL_HEX32(flags, fcntl(fds[1], F_GETFL));

		close(fds[0]);
		close(fds[1]);
	}

	close(zero_fd);
	kill(daemon_pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(0, daemon_wait(daemon_pid));
	snprintf(command, sizeof(command), "rm -rf %s", workdir);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
	daemon_start();
}

/* Nothing is lost if the terminal only takes a part of what is written */
void test_slow_terminal(void)
{
	char output[16];
	char data[4096];
	char expected[16] = "";
	int fds[2];
	int next = 100000;
	const int last = 120000;
	size_t len = 0;
	struct termios attributes;
	static const char start[] = "ocre 1 start\nid=id\n\n";

	TEST_ASSERT_EQUAL_INT(0, run("seq 100000 120000 > numbers.txt", output, sizeof(output)));
	const int input = open("numbers.txt", O_RDONLY | O_CLOEXEC);

	TEST_ASSERT_EQUAL_INT(0, openpty(&fds[0], &fds[1], NULL, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, tcgetattr(fds[1], &attributes));
	cfmakeraw(&attributes);
	TEST_ASSERT_EQUAL_INT(0, tcsetattr(fds[1], TCSANOW, &attributes));

	assert_ok(raw_request("ocre 1 create\nid=id\nimage=cat\n\n"), "id", "id");
	const int started = raw_connect();
	TEST_ASSERT_EQUAL_INT(0, ocre_platform_local_send(started, start, sizeof(start) - 1,
							  (const int[]){input, fds[1], fds[1]}, 3));

	while (next <= last) {
		struct pollfd pfd = {.fd = fds[0], .events = POLLIN};

		/* Each time after some time without space, but not always the same */

		usleep(next % 40 * 1000);
		TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 10000));

		ssize_t n = read(fds[0], data, sizeof(data));
		TEST_ASSERT_GREATER_THAN_INT(0, n);

		for (ssize_t i = 0; i < n; i++) {
			if (!len) {
				len = snprintf(expected, sizeof(expected), "%d\n", next++);
			}

			TEST_ASSERT_EQUAL_INT_MESSAGE(expected[strlen(expected) - len], data[i], expected);
			len--;
		}
	}

	assert_ok(started, "exit_code", "0");
	close(input);
	close(fds[0]);
	close(fds[1]);
	unlink("numbers.txt");
}

int main(void)
{
	struct rlimit limit;

	/* The usual limit is 1024. This is not enough for test_idle_clients_make_place(). The daemon gets ours. */

	if (!getrlimit(RLIMIT_NOFILE, &limit) && limit.rlim_cur < 2048) {
		limit.rlim_cur = limit.rlim_max < 2048 ? limit.rlim_max : 2048;
		setrlimit(RLIMIT_NOFILE, &limit);
	}

	UNITY_BEGIN();
	RUN_TEST(test_error_not_found);
	RUN_TEST(test_error_reasons);
	RUN_TEST(test_refused_requests);
	RUN_TEST(test_error_start_without_stdio);
	RUN_TEST(test_error_start_with_too_many_fds);
	RUN_TEST(test_another_daemon);
	RUN_TEST(test_messages_of_the_daemon);
	RUN_TEST(test_invalid_lists);
	RUN_TEST(test_partial_request);
	RUN_TEST(test_idle_client);
	RUN_TEST(test_many_requests_on_a_connection);
	RUN_TEST(test_idle_clients_make_place);
	RUN_TEST(test_idle_clients_give_files_back);
	RUN_TEST(test_reading_clients_give_files_back);
	RUN_TEST(test_connected_client_when_the_daemon_ends);
	RUN_TEST(test_idle_client_when_the_daemon_ends);
	RUN_TEST(test_daemon_tells_when_it_is_ready);
	RUN_TEST(test_client_gone_before_response);
	RUN_TEST(test_many_clients);
	RUN_TEST(test_long_id);
	RUN_TEST(test_many_containers);
	RUN_TEST(test_list_with_a_broken_container);
	RUN_TEST(test_messages_of_the_cli);
	RUN_TEST(test_start_and_remove_while_running);
	RUN_TEST(test_exit_status);
	RUN_TEST(test_start_not_executed);
	RUN_TEST(test_multiple_waiters);
	RUN_TEST(test_foreground_client_gone);
	RUN_TEST(test_foreground_client_with_a_worker);
	RUN_TEST(test_foreground_client_with_a_worker_during_a_request);
	RUN_TEST(test_foreground_cancelled);
	RUN_TEST(test_foreground_client_crashed_with_keep);
	RUN_TEST(test_half_closed_client);
	RUN_TEST(test_many_waiters);
	RUN_TEST(test_too_many_waiters);
	RUN_TEST(test_directory_of_a_container_deleted);
	RUN_TEST(test_remove_from_another_context);
	RUN_TEST(test_container_replaced_by_another_client);
	RUN_TEST(test_no_leaked_fds);
	RUN_TEST(test_memory_without_containers);
	RUN_TEST(test_memory_of_containers);
	RUN_TEST(test_arguments);
	RUN_TEST(test_large_arguments);
	RUN_TEST(test_too_large_arguments);
	RUN_TEST(test_foreground_stdio);
	RUN_TEST(test_start_stdio);
	RUN_TEST(test_detached_stdio);
	RUN_TEST(test_detached_explicit_stdin);
	RUN_TEST(test_kill_blocked_on_stdin);
	RUN_TEST(test_closed_stdout);
	RUN_TEST(test_cli_socket_option);
	RUN_TEST(test_daemon_invalid_options);
	RUN_TEST(test_daemon_working_directory_option);
	RUN_TEST(test_daemon_only_signed_images);
	RUN_TEST(test_daemon_addresses);
	RUN_TEST(test_tcp_without_key_needs_an_option);
	RUN_TEST(test_two_daemons_without_pid_file);
	RUN_TEST(test_cli_without_daemon);
	RUN_TEST(test_cli_images_from_another_directory);
	RUN_TEST(test_second_daemon_same_socket);
	RUN_TEST(test_second_daemon_same_pid_file);
	RUN_TEST(test_daemon_does_not_overwrite_files);
	RUN_TEST(test_daemon_log_file);
	RUN_TEST(test_daemon_invalid_log_file);
	RUN_TEST(test_daemon_of_another_user);
	RUN_TEST(test_pid_file_symbolic_link);
	RUN_TEST(test_daemon_without_stdio);
	RUN_TEST(test_background_daemon_same_terminal);
	RUN_TEST(test_image_is_not_a_file);
	RUN_ATTACH_TESTS();
	RUN_TEST(test_attach_protocol);
	RUN_TEST(test_attach_client_gone_while_writing);
	RUN_TEST(test_restart_policy);
	RUN_TEST(test_boot_fails);
	RUN_TEST(test_daemon_restart_after_crash);
	RUN_TEST(test_containers_are_kept);
	RUN_TEST(test_end_without_containers);
	RUN_TEST(test_leftovers_are_removed);
	RUN_TEST(test_socket_permissions);
	RUN_TEST(test_socket_of_a_group);
	RUN_TEST(test_terminate_while_running);
	RUN_TEST(test_cli_auto_remove);
	RUN_TEST(test_auto_remove_exit_code);
	RUN_TEST(test_auto_remove_short_containers);
	RUN_TEST(test_download);
	RUN_TEST(test_logs_client_gone);
	RUN_TEST(test_attach_client_gone_with_a_full_terminal);
	RUN_TEST(test_download_client_gone_with_a_full_terminal);
	RUN_TEST(test_streams_in_the_connection);
	RUN_TEST(test_streams_client_gone);
	RUN_TEST(test_output_that_nobody_reads);
	RUN_TEST(test_slow_terminal);
	return UNITY_END();
}
