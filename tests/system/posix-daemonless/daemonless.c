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
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>

#include "../apps/image.h"
#include "../apps/shared_heap_wasm.h"
#include "../apps/sleep_wasm.h"
#include "../memory.h"
#include "../../unit/common/skipped.h"

#include "../../../src/programs/common/local.h"

/* Tests for the daemonless library and command line, that do not make sense for the Ocre Library */

/* These must be run from the build directory of Ocre */
#define OCRE_PATH	 "./src/programs/daemonless/ocre"
#define OCRED_PATH	 "./src/programs/daemon/ocred/ocred"
#define OCRE_CLIENT_PATH "./src/programs/daemon/ocre"
#define WORKDIR		 "./src/ocre/var/lib/ocre"

/* It never exits by itself. So, if it exits, then it was killed, and the tests do not depend on how fast that is. */
#define SLEEP_IMAGE	 "sleep"

/* This one exits by itself after 5 seconds */
#define SLEEP5_IMAGE	 "sleep5_return0"

/* These are only here to not block forever if something is wrong. The machine can be very slow. */
#define TIMEOUT_S	 60
#define TIMEOUT		 "timeout 60 "
#define POLL_INTERVAL_US 20000
#define POLL_COUNT	 (TIMEOUT_S * 1000000 / POLL_INTERVAL_US)

#include "../shared_heap.h"
#include "../supervisor.h"

#define CONCURRENCY 16

static struct ocre_context *context;

/* The supervisors are forks of this process, so they can use the same clock. It stops at this time, if there is one. */
static int64_t *clock_stop;

#define LAYERS WORKDIR "/images/layers"

static bool images_are_hidden;

/* An image cannot be removed while a container uses it. So this is what happens if the disk loses its files. */
static void hide_images(void)
{
	TEST_ASSERT_EQUAL_INT(0, rename(LAYERS, WORKDIR "/layers"));
	images_are_hidden = true;
}

static void show_images(void)
{
	images_are_hidden = false;
	rmdir(LAYERS);
	TEST_ASSERT_EQUAL_INT(0, rename(WORKDIR "/layers", LAYERS));
}

void setUp(void)
{
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);
	write_image(context, SLEEP_IMAGE, sleep_wasm, sizeof(sleep_wasm));
}

void tearDown(void)
{
	if (clock_stop) {
		munmap(clock_stop, sizeof(*clock_stop));
		clock_stop = NULL;
	}

	/* If the test has failed in the meantime. Otherwise, the next ones would have no images. */

	if (images_are_hidden) {
		show_images();
	}

	ocre_destroy_context(context);
}

/* Helpers */

/* Run a shell command, and get its output. The output only ends when nothing else holds the pipe. */
static int run(const char *command, char *output, size_t size)
{
	size_t len = 0;

	FILE *f = popen(command, "r");
	TEST_ASSERT_NOT_NULL(f);

	while (len < size - 1) {
		struct pollfd pfd = {.fd = fileno(f), .events = POLLIN};
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, TIMEOUT_S * 1000), "The output did not end");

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

static void read_file(const char *path, char *data, size_t size)
{
	FILE *f = fopen(path, "r");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

	data[fread(data, 1, size - 1, f)] = '\0';

	fclose(f);
}

static bool wait_for_status(const char *id, ocre_container_status_t status)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		struct ocre_container *container = ocre_context_get_container_by_id(context, id, NULL);
		if (container && ocre_container_get_status(container) == status) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Run a container in the foreground, with a process group for it, as a shell with a terminal does */
static pid_t run_foreground(const char *id, int ignored_signal)
{
	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		setpgid(0, 0);
		if (ignored_signal) {
			signal(ignored_signal, SIG_IGN);
		}
		execl(OCRE_PATH, "ocre", "run", "-n", id, SLEEP_IMAGE, NULL);
		_exit(127);
	}

	TEST_ASSERT_TRUE(wait_for_status(id, OCRE_CONTAINER_STATUS_RUNNING));

	return pid;
}

/* Returns -1 if there are too many connections that nobody has accepted */
static int connect_without_waiting(const char *id)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};
	const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);
	snprintf(address.sun_path, sizeof(address.sun_path), WORKDIR "/containers/%s/ctl", id);

	if (connect(s, (const struct sockaddr *)&address, sizeof(address))) {
		TEST_ASSERT_EQUAL_INT(EAGAIN, errno);
		close(s);
		return -1;
	}

	return s;
}

/* A zombie is not alive */
static bool is_alive(pid_t pid)
{
	char path[64];
	char state = 'Z';

	snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);

	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}

	TEST_ASSERT_EQUAL_INT(1, fscanf(f, "%*d (%*[^)]) %c", &state));
	fclose(f);

	return state != 'Z';
}

/* Get the PID of the process that runs the container. It is the only child of the supervisor. */
static pid_t get_process(const char *id)
{
	char path[64];
	struct dirent *entry;
	pid_t process = -1;
	const pid_t supervisor = get_supervisor(id);

	DIR *dir = opendir("/proc");
	TEST_ASSERT_NOT_NULL(dir);

	while (process < 0 && (entry = readdir(dir))) {
		int pid, parent;
		char state;

		snprintf(path, sizeof(path), "/proc/%.16s/stat", entry->d_name);

		FILE *f = atoi(entry->d_name) > 0 ? fopen(path, "r") : NULL;
		if (!f) {
			continue;
		}

		if (fscanf(f, "%d (%*[^)]) %c %d", &pid, &state, &parent) == 3 && parent == supervisor &&
		    state != 'Z') {
			process = pid;
		}

		fclose(f);
	}

	closedir(dir);
	TEST_ASSERT_GREATER_THAN_INT(1, process);

	return process;
}

static struct ocre_container *create(const char *image, const char *id, bool detached,
				     const struct ocre_container_args *args)
{
	struct ocre_container *container = ocre_context_create_container(context, image, id, detached, args, NULL);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

static struct ocre_container *create_auto_remove(const char *image)
{
	struct ocre_container *container = ocre_context_create_container(
		context, image, "id", true, &(const struct ocre_container_args){.auto_remove = true}, NULL);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

static bool wait_until_removed(void)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		if (!ocre_context_get_container_count(context)) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Run a function in many processes at the same time, and count the ones that returned zero */
static int run_concurrently(int (*func)(void))
{
	int succeeded = 0;
	int go[2];
	pid_t pids[CONCURRENCY];

	TEST_ASSERT_EQUAL_INT(0, pipe(go));

	for (int i = 0; i < CONCURRENCY; i++) {
		pids[i] = fork();
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pids[i]);

		if (!pids[i]) {
			char c;

			/* Everybody gets an end of file at the same time */

			close(go[1]);
			ssize_t rc = read(go[0], &c, 1);
			(void)rc;
			_exit(func() ? 1 : 0);
		}
	}

	close(go[0]);
	close(go[1]);

	for (int i = 0; i < CONCURRENCY; i++) {
		int status;

		TEST_ASSERT_EQUAL_INT(pids[i], waitpid(pids[i], &status, 0));
		TEST_ASSERT_TRUE(WIFEXITED(status));
		succeeded += !WEXITSTATUS(status);
	}

	return succeeded;
}

/* The containers are shared between processes */

void test_detached_outlives_command(void)
{
	char output[1024];

	/* This would never end if the container kept our pipe */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -d -n id " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\nid\tRUNNING\t" SLEEP_IMAGE "\n", output);

	/* It cannot be started or removed */

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " start id 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " rm id 2>&1", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\nid\tSTOPPED\t" SLEEP_IMAGE "\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);
}

void test_exit_code_is_kept(void)
{
	char output[1024];

	/* The command returns the exit code of the container */

	TEST_ASSERT_EQUAL_INT(1, run(OCRE_PATH " run -n id return1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("1\n", output);
}

void test_configuration_is_kept(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create -n id print_args one 'two words'", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=one\nargv[2]=two words\n"));
}

void test_rootfs_is_kept(void)
{
	char output[2048];
	struct stat st;

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -n id -k filesystem filesystem", output, sizeof(output)));
	TEST_ASSERT_NULL(strstr(output, "Directory exists"));

	/* The container has its own directory, without the files that we use */

	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/rootfs/folder/test.txt", &st));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/rootfs/config", &st));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Directory exists"));

	/* There is no root filesystem if it was not requested */

	create("return0", "other", false, NULL);
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/other/rootfs", &st));
}

void test_detached_output_goes_to_the_log(void)
{
	char output[1024];

	/* More than once, because only the last output is kept */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -d -n id print_args hello", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id 2>&1", output, sizeof(output)));

	char *line = strstr(output, "argv[1]=hello\n");
	TEST_ASSERT_NOT_NULL(line);
	TEST_ASSERT_NULL(strstr(line + 1, "argv[1]=hello\n"));

	/* There is no input, so this does not wait for us */

	TEST_ASSERT_EQUAL_INT(0, run("sleep 4 | " OCRE_PATH " run -d -n cat cat", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("cat", OCRE_CONTAINER_STATUS_EXITED));
}

void test_foreground_uses_the_standard_streams(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run("echo hello | " OCRE_PATH " run cat", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);

	/* They can also be closed */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -n id cat <&- >&- 2>&-", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_EXITED));
}

void test_containers_are_listed_by_age(void)
{
	char output[1024];

	create("return0", "c", false, NULL);
	create("return0", "a", false, NULL);
	create("return0", "b", false, NULL);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n"
				 "c\tCREATED\treturn0\n"
				 "a\tCREATED\treturn0\n"
				 "b\tCREATED\treturn0\n",
				 output);
}

void test_container_replaced_by_another_process(void)
{
	char output[1024];

	struct ocre_container *container = create("return0", "id", false, NULL);
	TEST_ASSERT_EQUAL_STRING("return0", ocre_container_get_image(container));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
	TEST_ASSERT_NULL(ocre_container_get_image(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(container));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create -n id return1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("return1", ocre_container_get_image(container));
}

void test_long_names(void)
{
	char id[257];

	/* As long as the name of a directory can be, which is more than what fits in the address of a socket */

	memset(id, 'a', sizeof(id));
	id[255] = '\0';

	struct ocre_container *container = create(SLEEP_IMAGE, id, true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	id[255] = 'a';
	id[256] = '\0';

	TEST_ASSERT_NULL(ocre_context_create_container(context, SLEEP_IMAGE, id, true, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_long_working_directory(void)
{
	char name[201];
	char output[4096];
	char command[2048];

	memset(name, 'd', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';

	snprintf(command, sizeof(command),
		 "rm -rf ./%s && " OCRE_PATH " -w ./%s ps && " OCRE_PATH " save " SLEEP_IMAGE " | " OCRE_PATH
		 " -w ./%s load",
		 name, name, name);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));

	snprintf(command, sizeof(command),
		 OCRE_PATH " -w ./%s run -d -n id " SLEEP_IMAGE " && " OCRE_PATH " -w ./%s ps id | grep RUNNING", name,
		 name);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));

	snprintf(command, sizeof(command), OCRE_PATH " -w ./%s kill id && " OCRE_PATH " -w ./%s wait id && rm -rf ./%s",
		 name, name, name);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
}

#ifndef OCRE_TEST_SANITIZER
/* It is less than 1 MB, and more than 8 MB if the stack of the container has the default size of the system */
void test_memory_of_the_process(void)
{
	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	int memory = anonymous_memory_kb(get_process("id"));
	int supervisor_memory = anonymous_memory_kb(get_supervisor("id"));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	/* About 1 MB of this is from the libraries for the downloads. It was used before the process was started, so
	 * all the processes share it.
	 */

	TEST_ASSERT_LESS_THAN_INT(4 * 1024, memory);
	TEST_ASSERT_LESS_THAN_INT(2 * 1024, supervisor_memory);
}
#else
SKIPPED_TEST(test_memory_of_the_process, "A sanitizer needs much more memory than the processes of Ocre")
#endif

/* Failures */

/* The process of the container crashes, for example because of an error in the runtime engine */
void test_process_crashed(void)
{
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, kill(get_process("id"), SIGABRT));

	/* It is known how it ended */

	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("134\n", output);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
}

/* A supervisor that does not react must not stop the others from ending. After some time, it is killed. */
void test_shut_down_with_suspended_supervisor(void)
{
	struct local *local = ocre_local_open(WORKDIR, true, NULL);

	TEST_ASSERT_NOT_NULL(local);

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	struct ocre_container *other = create(SLEEP_IMAGE, "other", true, NULL);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(other, NULL));

	const pid_t supervisor = get_supervisor("id");

	TEST_ASSERT_EQUAL_INT(0, kill(supervisor, SIGSTOP));

	/* More than the connections that can wait for a supervisor */

	for (int i = 0; i < 40; i++) {
		TEST_ASSERT_GREATER_OR_EQUAL_INT(1, ocre_local_shut_down(local, false));
	}

	TEST_ASSERT_TRUE(wait_for_status("other", OCRE_CONTAINER_STATUS_STOPPED));
	TEST_ASSERT_EQUAL_INT(1, ocre_local_shut_down(local, false));
	TEST_ASSERT_TRUE(is_alive(supervisor));

	/* Also if there are so many clients that it is not possible to connect anymore */

	int clients[20];
	int count = 0;

	while (count < 20 && (clients[count] = connect_without_waiting("id")) >= 0) {
		count++;
	}

	TEST_ASSERT_LESS_THAN_INT(20, count);
	TEST_ASSERT_EQUAL_INT(1, ocre_local_shut_down(local, true));

	for (int i = 0; i < POLL_COUNT && is_alive(supervisor); i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_FALSE(is_alive(supervisor));
	TEST_ASSERT_EQUAL_INT(0, ocre_local_shut_down(local, true));

	while (count) {
		close(clients[--count]);
	}

	ocre_local_close(local);
}

/* The container can be killed even if its process does not react */
void test_process_hangs(void)
{
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, kill(get_process("id"), SIGSTOP));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
}

void test_supervisor_killed(void)
{
	int status;
	struct stat st;

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	pid_t process = get_process("id");
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));

	/* It is not running, even if nobody could say so. There can be a zombie, if nobody collects it. */

	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_EXITED));

	for (int i = 0; i < POLL_COUNT && is_alive(process); i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_FALSE(is_alive(process));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));

	/* It can be used again, even if the old control socket is still there */

	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
}

/* Who is already waiting also gets the result */
void test_supervisor_killed_while_waiting(void)
{
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	int status;
	const pid_t supervisor = get_supervisor("id");
	const pid_t killer = fork_until_client_waits("id");

	if (!killer) {
		_exit(kill(supervisor, SIGKILL) ? 1 : 0);
	}

	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
	TEST_ASSERT_EQUAL_INT(killer, waitpid(killer, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);
}

/* The command can be killed at any time. The process of the container must never wait for it forever. */
void test_command_killed_while_starting(void)
{
	for (int i = 0; i < 40; i++) {
		struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);

		pid_t pid = fork();
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

		if (!pid) {
			close(STDOUT_FILENO);
			execl(OCRE_PATH, "ocre", "start", "id", NULL);
			_exit(127);
		}

		usleep(i * 500);
		kill(pid, SIGKILL);
		TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, NULL, 0));

		/* Either it runs, or it can be started */

		if (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_RUNNING) {
			ocre_container_start(container, NULL);
		}

		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

		/* This is much faster than waiting for the container to notice that it was killed */

		TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}
}

void test_start_fails(void)
{
	int status;

	struct ocre_container *container = create("return1", "id", false, NULL);

	hide_images();
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* It works if the reason is gone */

	show_images();
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* The result of the last run is kept if it fails again */

	hide_images();
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
	show_images();
}

void test_invalid_configuration(void)
{
	const struct ocre_container_args args = {.mounts = (const char *[]){"/tmp:relative", NULL}};

	/* None of these leaves anything behind */

	TEST_ASSERT_NULL(ocre_context_create_container(context, "return0", "id", false,
						       &(const struct ocre_container_args){.runtime = "none"}, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "return0", "id", false, &args, NULL));
	TEST_ASSERT_NULL(ocre_context_create_container(context, "missing", "id", false, NULL, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_invalid_names(void)
{
	char output[1024];

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " create -n ../x return0 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Invalid characters in container ID '../x'"));

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " create -n id ../x 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "'../x'"));

	TEST_ASSERT_LESS_THAN_INT(0, access(WORKDIR "/x", F_OK));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_directory_that_is_not_a_container(void)
{
	char output[1024];

	/* Left by a command that was ended while it created or removed a container */

	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/id", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/id/rootfs", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/.removed-0", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/.removed-0/rootfs", 0755));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "id", NULL));

	/* Another process creates a container at the same time. This one could be the one that it creates. */

	const int lock = open(WORKDIR "/containers", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, lock);
	TEST_ASSERT_EQUAL_INT(0, flock(lock, LOCK_SH | LOCK_NB));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " create -n id return0 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "it is not a container. Remove it first\n"));
	TEST_ASSERT_EQUAL_INT(0, access(WORKDIR "/containers/.removed-0", F_OK));
	close(lock);

	/* Nobody else is there */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create -n id return0 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_NOT_EQUAL_INT(0, access(WORKDIR "/containers/.removed-0", F_OK));

	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/.removed-0", 0755));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " boot", output, sizeof(output)));
	TEST_ASSERT_NOT_EQUAL_INT(0, access(WORKDIR "/containers/.removed-0", F_OK));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));
}

/* Whoever starts the command can ignore the end of its processes, and this is inherited */
void test_ignored_child_signal(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run("trap '' CHLD; " OCRE_PATH " run -n id print_args 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("argv[0]=/print_args.wasm\n", output);
	TEST_ASSERT_EQUAL_INT(0, run("trap '' CHLD; " OCRE_PATH " start id 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("argv[0]=/print_args.wasm\n", output);
}

/* Signals */

void test_interrupt_foreground(void)
{
	int status;
	pid_t pid = run_foreground("id", 0);

	/* The same as Ctrl-C */

	TEST_ASSERT_EQUAL_INT(0, kill(-pid, SIGINT));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFSIGNALED(status));

	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
}

void test_kill_foreground_command(void)
{
	int status;
	pid_t pid = run_foreground("id", 0);

	/* It does not have a chance to tell the process of the container */

	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));

	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
}

void test_foreground_ignores_hang_up(void)
{
	int status;
	pid_t pid = run_foreground("id", SIGHUP);

	/* The same as closing the terminal, if it was started with nohup */

	TEST_ASSERT_EQUAL_INT(0, kill(-pid, SIGHUP));
	usleep(500000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "id", NULL)));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(ocre_context_get_container_by_id(context, "id", NULL), NULL));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status));
}

void test_detached_survives_interrupt(void)
{
	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		/* The shell is still in the process group after the command is done */

		setpgid(0, 0);
		int rc = system(OCRE_PATH " run -d -n id " SLEEP_IMAGE " > /dev/null");
		kill(0, SIGINT);
		_exit(rc);
	}

	int status;
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFSIGNALED(status));

	usleep(500000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "id", NULL)));
}

/* For example, when the system shuts down. The container is asked to end, and not killed. */
void test_terminate_supervisor(void)
{
	char status[16];
	struct stat st;

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	read_file(WORKDIR "/containers/id/status", status, sizeof(status));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_TERM), atoi(status));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
}

/* Another command can remove it at any moment. This is not an error, for example while "ocre stop" waits for it. */
void test_status_of_removed_container(void)
{
	char output[256];

	struct ocre_container *container = create("return0", "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));

	int fd = open(WORKDIR "/messages", O_CREAT | O_RDWR | O_TRUNC, 0600);
	int saved = dup(STDERR_FILENO);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, dup2(fd, STDERR_FILENO));

	ocre_container_status_t status = ocre_container_get_status(container);

	dup2(saved, STDERR_FILENO);
	close(saved);
	close(fd);
	read_file(WORKDIR "/messages", output, sizeof(output));
	unlink(WORKDIR "/messages");

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_UNKNOWN, status);
	TEST_ASSERT_EQUAL_STRING("", output);
}

/* Control socket */

void test_control_socket(void)
{
	struct stat st;

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);

	/* It only exists while the container runs */

	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_TRUE(S_ISSOCK(st.st_mode));

	/* Nobody else can use it */

	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id", &st));
	TEST_ASSERT_EQUAL_HEX(0700, st.st_mode & 0777);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));
}

void test_silent_and_invalid_clients(void)
{
	char c;
	char output[128];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* It gives up on the ones that do not send anything, or only a part of a request */

	int silent = connect_control("id");
	int half = connect_control("id");
	TEST_ASSERT_EQUAL_INT(12, write(half, "ocre 1 kill\n", 12));

	/* It refuses what is not a request, and then hangs up */

	int invalid = connect_control("id");
	TEST_ASSERT_EQUAL_INT(6, write(invalid, "ping\n\n", 6));

	TEST_ASSERT_GREATER_THAN_INT(0, read(invalid, output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, strncmp(output, "ocre 1 error malformed\n", 23));
	TEST_ASSERT_EQUAL_INT(0, read(invalid, output, sizeof(output)));
	close(invalid);

	/* The others do not disturb who comes later */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));

	const int sockets[] = {silent, half};

	for (size_t i = 0; i < sizeof(sockets) / sizeof(sockets[0]); i++) {
		TEST_ASSERT_LESS_OR_EQUAL_INT(0, read(sockets[i], &c, 1));
		close(sockets[i]);
	}

	/* A client that is still there does not prevent the container from exiting */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	silent = connect_control("id");
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	close(silent);
}

/* Races between processes */

static int create_same_id(void)
{
	return ocre_context_create_container(context, "return0", "id", false, NULL, NULL) ? 0 : -1;
}

static int create_random_id(void)
{
	return ocre_context_create_container(context, "return0", NULL, false, NULL, NULL) ? 0 : -1;
}

static int start_same_id(void)
{
	return ocre_container_start(ocre_context_get_container_by_id(context, "id", NULL), NULL);
}

static int remove_same_id(void)
{
	return ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "id", NULL), NULL);
}

static int wait_same_id(void)
{
	int status;

	if (ocre_container_wait(ocre_context_get_container_by_id(context, "id", NULL), &status, -1, NULL)) {
		return -1;
	}

	/* Each of the waiters tries to start it again as soon as possible */

	return ocre_container_start(ocre_context_get_container_by_id(context, "id", NULL), NULL);
}

void test_concurrent_create(void)
{
	TEST_ASSERT_EQUAL_INT(1, run_concurrently(create_same_id));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	TEST_ASSERT_EQUAL_INT(CONCURRENCY, run_concurrently(create_random_id));
	TEST_ASSERT_EQUAL_INT(1 + CONCURRENCY, ocre_context_get_container_count(context));
}

static int open_new_directory(void)
{
	return ocre_create_context("./new", NULL) ? 0 : -1;
}

void test_concurrent_first_use(void)
{
	char output[1024];

	/* All of them try to create the directories. It is hard to make them collide, so try more than once. */

	for (int i = 0; i < 50; i++) {
		TEST_ASSERT_EQUAL_INT(0, run("rm -rf ./new", output, sizeof(output)));
		TEST_ASSERT_EQUAL_INT(CONCURRENCY, run_concurrently(open_new_directory));
	}
}

void test_concurrent_start_and_remove(void)
{
	/* Some of the waiters can be late, so it must exit by itself */

	create(SLEEP5_IMAGE, "id", true, NULL);

	TEST_ASSERT_EQUAL_INT(1, run_concurrently(start_same_id));

	struct ocre_container *container = ocre_context_get_container_by_id(context, "id", NULL);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* Nobody can remove it while it runs */

	TEST_ASSERT_EQUAL_INT(0, run_concurrently(remove_same_id));

	/* Waiting for it must not prevent it from being started again. The late ones wait for the next run, so there
	 * can be many runs. Kill each one, or this can take longer than a minute.
	 */

	pid_t killer = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, killer);

	while (!killer) {
		usleep(300000);
		ocre_container_kill(container, NULL);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, run_concurrently(wait_same_id));
	TEST_ASSERT_EQUAL_INT(0, kill(killer, SIGKILL));
	TEST_ASSERT_EQUAL_INT(killer, waitpid(killer, NULL, 0));

	/* The last one might have been killed already */

	ocre_container_kill(container, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(1, run_concurrently(remove_same_id));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

/* The daemon cannot use the same directory at the same time */

static pid_t start_daemon(const char *socket_path)
{
	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		char pid_file[64];

		snprintf(pid_file, sizeof(pid_file), "/tmp/ocre-test-%d.pid", (int)getpid());
		execl(OCRED_PATH, "ocred", "-H", socket_path, "-P", pid_file, NULL);
		_exit(127);
	}

	return pid;
}

void test_daemon_in_the_same_directory(void)
{
	int status;
	char command[256];
	char output[1024];
	char socket_path[64];

	snprintf(socket_path, sizeof(socket_path), "/tmp/ocre-test-%d.sock", (int)getpid());

	/* The containers are in the directory, so it does not matter which program has created or started them */

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* But the daemon needs the directory only for itself, and this process is using it */

	pid_t pid = start_daemon(socket_path);
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, WEXITSTATUS(status));

	ocre_destroy_context(context);

	pid = start_daemon(socket_path);

	/* This prints the header even if it fails, so wait first until the daemon is ready */

	snprintf(command, sizeof(command),
		 "for i in $(seq 100); do " OCRE_CLIENT_PATH
		 " -H %s ps 2>/dev/null | grep id && break; sleep 0.1; done",
		 socket_path);
	int list_rc = run(command, output, sizeof(output));
	bool listed = !list_rc && !strcmp(output, "id\tRUNNING\t" SLEEP_IMAGE "\n");

	int rc = run(OCRE_PATH " ps 2>&1", output, sizeof(output));

	/* It kills all the containers when it is stopped */

	kill(pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(listed);
	TEST_ASSERT_NOT_EQUAL_INT(0, rc);
	TEST_ASSERT_NOT_NULL(strstr(output, "in use by a daemon"));

	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);
	container = ocre_context_get_container_by_id(context, "id", NULL);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
}

void test_working_directory_option(void)
{
	char output[1024];

	create("return0", "id", false, NULL);

	TEST_ASSERT_EQUAL_INT(
		0, run("rm -rf ./other && mkdir ./other && " OCRE_PATH " -w ./other ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " save return1 | " OCRE_PATH " -w ./other load > /dev/null && " OCRE_PATH
					       " -w ./other run -n new return1; " OCRE_PATH " -w ./other wait new",
				     output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("1\n", output);
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "new", NULL));
}

/* Returns the value that was in the shared heap of the working directory, and adds one to it */
static int use_shared_heap(const char *workdir)
{
	char command[512];
	char output[1024];

	snprintf(command, sizeof(command),
		 OCRE_PATH " -w %s run -n heap -k ocre:shared_heap shared_heap; " OCRE_PATH
			   " -w %s wait heap && " OCRE_PATH " -w %s rm heap",
		 workdir, workdir, workdir);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));

	return atoi(output);
}

void test_shared_heap_of_each_working_directory(void)
{
	char output[1024];

	write_image(context, "shared_heap", shared_heap_wasm, sizeof(shared_heap_wasm));
	TEST_ASSERT_EQUAL_INT(0, run("rm -rf ./other && mkdir ./other && " OCRE_PATH " -w ./other ps && " OCRE_PATH
				     " save shared_heap | " OCRE_PATH " -w ./other load",
				     output, sizeof(output)));

	/* They can have any value at the beginning */

	int first = use_shared_heap(WORKDIR);
	int other = use_shared_heap("./other");

	TEST_ASSERT_EQUAL_INT((first + 1) % 256, use_shared_heap(WORKDIR));
	TEST_ASSERT_EQUAL_INT((other + 1) % 256, use_shared_heap("./other"));

	/* It is the same directory with another name */

	TEST_ASSERT_EQUAL_INT((other + 2) % 256, use_shared_heap("./src/../other/."));

	/* The memory stays until the system restarts */

	TEST_ASSERT_EQUAL_INT(0, remove_shared_heap(WORKDIR));
	TEST_ASSERT_EQUAL_INT(0, remove_shared_heap("./other"));
	remove_image(context, "shared_heap");
}

#define OCRE_CLI OCRE_PATH
#include "../attach.h"

/* Count the lines with this text in the log of the container */
static int count_in_log(const char *text)
{
	int count = 0;
	static char log[65536];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id 2>&1", log, sizeof(log)));

	for (const char *s = log; (s = strstr(s, text)); s++) {
		count++;
	}

	return count;
}

static bool wait_for_log(const char *text, int count)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		if (count_in_log(text) >= count) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Wait until there is no supervisor that can start the container again */
static bool wait_until_given_up(void)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		if (access(WORKDIR "/containers/id/restart", F_OK)) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

void test_restart_always(void)
{
	int count;
	char output[1024];

	/* The supervisor does not keep the output of the command open */

	TEST_ASSERT_EQUAL_INT(
		0, run(OCRE_PATH " run -d -n id --restart always print_args marker", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);

	/* The log has the output of all the runs */

	TEST_ASSERT_TRUE(wait_for_log("marker", 4));

	/* It runs, or it waits for the next start */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
	count = count_in_log("marker");
	usleep(2500000);
	TEST_ASSERT_EQUAL_INT(count, count_in_log("marker"));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " kill id 2>/dev/null", output, sizeof(output)));

	/* The user can start it again, and the log starts from the beginning */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_LESS_THAN_INT(count, count_in_log("marker"));
	TEST_ASSERT_TRUE(wait_for_log("marker", 3));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
}

int64_t __real_ocred_server_now(void);
int64_t __wrap_ocred_server_now(void);

int64_t __wrap_ocred_server_now(void)
{
	const int64_t now = __real_ocred_server_now();
	const int64_t stop = clock_stop ? __atomic_load_n(clock_stop, __ATOMIC_SEQ_CST) : 0;

	return stop && now > stop ? stop : now;
}

/* The processes that are started before the first call do not see it */
static void stop_clock(bool stop)
{
	if (!clock_stop) {
		clock_stop = mmap(NULL, sizeof(*clock_stop), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		TEST_ASSERT_TRUE(clock_stop != MAP_FAILED);
	}

	__atomic_store_n(clock_stop, stop ? __real_ocred_server_now() : 0, __ATOMIC_SEQ_CST);
}

/* The library has the same test in container_restart.c, but the supervisor has its own code for this */
void test_restart_waiting(void)
{
	int status;
	struct ocre_error error;
	const struct ocre_container_args args = {
		.argv = (const char *[]){"marker", NULL},
		.restart = "always",
	};

	stop_clock(true);

	struct ocre_container *container = create("print_args", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	for (int i = 0; i < 2; i++) {
		/* It has run once, and the time of the next start does not come */

		TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_EXITED));
		usleep(300000);
		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));
		TEST_ASSERT_EQUAL_INT(1, count_in_log("marker"));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, 0), status);
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_pause(container, &error));
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_RUNNING, error.code);
		TEST_ASSERT_EQUAL_STRING("Container 'id' is not running", error.text);
		ocre_error_clear(&error);
		TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_unpause(container, NULL));

		/* The user does not have to wait, and this is a new log */

		if (!i) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		}
	}

	stop_clock(false);
	TEST_ASSERT_TRUE(wait_for_log("marker", 3));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* It can also be killed and removed while it waits */

	stop_clock(true);

	for (int i = 0; i < 2; i++) {
		container = create("print_args", "id", true, &args);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_EXITED));

		if (i) {
			TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
			TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container, NULL));
			TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	}

	stop_clock(false);
}

void test_restart_on_failure(void)
{
	int status;
	const struct ocre_container_args args = {.restart = "on-failure:2"};

	/* It fails three times */

	struct ocre_container *container = create("return1", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, access(WORKDIR "/containers/id/restart", F_OK));
	TEST_ASSERT_TRUE(wait_until_given_up());
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* This is not a failure */

	container = create("return0", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_TRUE(wait_until_given_up());
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_EXITED, ocre_container_get_status(container));
}

void test_restart_after_crash(void)
{
	const struct ocre_container_args args = {.restart = "on-failure"};

	stop_clock(false);

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	for (int i = 0; i < 3; i++) {
		pid_t pid = get_process("id");

		/* The time of the next start does not come before we have seen that it has ended */

		stop_clock(true);
		TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));
		TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_EXITED));
		stop_clock(false);
		TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_RUNNING));
		TEST_ASSERT_NOT_EQUAL_INT(pid, get_process("id"));
	}

	/* This is what the user wants, even if it is a failure */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL, -1, NULL));
	usleep(1000000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
}

void test_restart_removed_while_waiting(void)
{
	const struct ocre_container_args args = {.restart = "always"};

	struct ocre_container *container = create("return0", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	/* It cannot be removed in the moments when it is running */

	bool removed = false;

	for (int i = 0; i < POLL_COUNT && !removed; i++) {
		removed = !ocre_context_remove_container(context, container, NULL);
	}

	TEST_ASSERT_TRUE(removed);
	usleep(1000000);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NOT_EQUAL_INT(0, access(WORKDIR "/containers/id", F_OK));
}

/* Everything else about the start at boot is in the test of the command line */
void test_concurrent_boot(void)
{
	char output[4096];
	const struct ocre_container_args args = {.restart = "always"};

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_EXITED));

	/* Only one of them starts it, and the others wait until this is done */

	TEST_ASSERT_EQUAL_INT(0,
			      run("for i in $(seq 16); do " TIMEOUT OCRE_PATH " boot 2>&1 || echo failed & done; wait",
				  output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("Starting container 'id'\n", output);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
}

/* The end of the last run is in its log. But now it runs again, and has not written anything yet. */
void test_follow_log_after_boot(void)
{
	char output[256];
	const struct ocre_container_args args = {.restart = "always"};

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " shutdown", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " boot", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run("timeout 1 " OCRE_PATH " logs -f id; echo $?", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("124\n", output);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
}

void test_boot_with_invalid_container(void)
{
	char output[1024];
	const struct ocre_container_args args = {.restart = "always"};

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_NULL(create(SLEEP_IMAGE, "bad", true, &args));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " shutdown", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run("echo garbage > " WORKDIR "/containers/bad/config && echo 0 > " WORKDIR
				     "/containers/bad/status",
				     output, sizeof(output)));

	/* It is ignored, and the others start */

	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " boot 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Failed to read the configuration"));
	TEST_ASSERT_NOT_NULL(strstr(output, "Starting container 'id'\n"));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm bad", output, sizeof(output)));
}

/* It is running, but its files cannot be opened. So nobody can end it, and this is not a success. */
void test_shutdown_with_unreadable_container(void)
{
	static const char config[] = WORKDIR "/containers/id/config";
	static const char saved[] = WORKDIR "/containers/id/saved";
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, rename(config, saved));
	TEST_ASSERT_EQUAL_INT(0, symlink("config", config));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " shutdown 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "There can be containers that are still running\n"), output);
	TEST_ASSERT_EQUAL_INT(0, rename(saved, config));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(TIMEOUT OCRE_PATH " shutdown 2>&1", output, sizeof(output)), output);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
}

void test_restart_invalid(void)
{
	static const char *const invalid[] = {
		"-d --restart sometimes",
		"-d --restart on-failure:x",
		"--restart always",
		"-d --rm --restart always",
	};
	char command[256];
	char output[1024];

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		snprintf(command, sizeof(command), OCRE_PATH " create %s return0 2>/dev/null", invalid[i]);
		TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), invalid[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create --rm --restart no return0", output, sizeof(output)));
}

void test_cli_auto_remove(void)
{
	int status;
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run --rm print_args --rm", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=--rm\n"));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create --rm -n id return1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(1, run(OCRE_PATH " start id", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -d --rm -n id " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* If someone is already waiting, it gets the exit code */

	const pid_t killer = fork_until_client_waits("id");

	if (!killer) {
		execl("/bin/sh", "sh", "-c", OCRE_PATH " kill id > /dev/null", NULL);
		_exit(127);
	}

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
	TEST_ASSERT_EQUAL_INT(killer, waitpid(killer, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " run --unknown return0 2>&1", output, sizeof(output)));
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

		TEST_ASSERT_TRUE(wait_until_removed());
	}
}

/* A client has connected to the supervisor, and is slow. In the meantime, there is a new container with the same name.
 */
void test_remove_too_late(void)
{
	char output[128];
	static const char request[] = "ocre 1 remove\nid=id\n\n";
	struct ocre_container *container = create_auto_remove(SLEEP_IMAGE);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	const int slow = connect_control("id");

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	TEST_ASSERT_TRUE(wait_until_removed());
	TEST_ASSERT_NOT_NULL(create(SLEEP_IMAGE, "id", true, NULL));

	/* Without an answer, the client looks again for the container. The supervisor can already be gone. */

	send(slow, request, strlen(request), MSG_NOSIGNAL);
	TEST_ASSERT_LESS_OR_EQUAL_INT(0, read(slow, output, sizeof(output)));
	close(slow);
	TEST_ASSERT_NOT_NULL(ocre_context_get_container_by_id(context, "id", NULL));
}

void test_auto_remove_failures(void)
{
	char output[1024];

	/* Interrupted */

	struct ocre_container *container = create_auto_remove(SLEEP_IMAGE);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGTERM));
	TEST_ASSERT_TRUE(wait_until_removed());

	/* It does not start */

	container = create_auto_remove("return0");
	hide_images();
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	show_images();
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	/* It is already running, so it must not be removed by who fails to start it */

	container = create_auto_remove(SLEEP_IMAGE);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* If its process is killed, it is removed by the next command */

	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));
	TEST_ASSERT_TRUE(wait_until_removed());
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);
}

/* A container cannot be created while a volume is removed, and the other way around. Otherwise, the volume could be
 * removed just before the container is in the list of the ones that use it.
 */
void test_volume_lock(void)
{
	static const char create_command[] = " create -n id -v test-lock:/data return0 2>&1";
	static const char remove_command[] = " volume rm test-lock 2>&1";
	char output[1024];
	const char *const commands[] = {create_command, remove_command, create_command, remove_command};

	/* The third one is while another container is created. If both could fill the volume, it would get the files of
	 * two images.
	 */

	const int held[] = {LOCK_EX, LOCK_SH, LOCK_SH, LOCK_EX};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		char command[256];

		/* As another process that does the opposite */

		int fd = open(WORKDIR "/containers", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
		TEST_ASSERT_EQUAL_INT(0, flock(fd, held[i]));

		snprintf(command, sizeof(command), "timeout 1 " OCRE_PATH "%s", commands[i]);
		TEST_ASSERT_EQUAL_INT(124, run(command, output, sizeof(output)));

		close(fd);

		snprintf(command, sizeof(command), TIMEOUT OCRE_PATH "%s", commands[i]);

		if (commands[i] == remove_command) {
			/* The container still uses it */

			TEST_ASSERT_NOT_EQUAL_INT(0, run(command, output, sizeof(output)));
			TEST_ASSERT_NOT_NULL(strstr(output, "is used by container 'id'\n"));
			TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
		}

		TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), output);
	}
}

/* All the logins are in one file, so each change needs the one before it */
void test_login_lock(void)
{
	static const char file[] = WORKDIR "/auth.json";
	static const char logins[] = "{\"auths\":{\"a.io\":{\"auth\":\"YTpi\"},\"b.io\":{\"auth\":\"Yzpk\"}}}";
	char output[1024];
	char text[1024];
	FILE *f = fopen(file, "w");

	TEST_ASSERT_NOT_NULL(f);
	TEST_ASSERT_GREATER_THAN_INT(0, fputs(logins, f));
	TEST_ASSERT_EQUAL_INT(0, fclose(f));

	/* As another process that changes them. It has read the file already. */

	int fd = open(WORKDIR "/images/layers", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(0, flock(fd, LOCK_EX));
	TEST_ASSERT_EQUAL_INT(124, run("timeout 1 " OCRE_PATH " logout a.io 2>&1", output, sizeof(output)));
	read_file(file, text, sizeof(text));
	TEST_ASSERT_EQUAL_STRING(logins, text);
	close(fd);

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(TIMEOUT OCRE_PATH " logout a.io 2>&1", output, sizeof(output)), output);
	read_file(file, text, sizeof(text));
	TEST_ASSERT_NULL_MESSAGE(strstr(text, "a.io"), text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "b.io"), text);
	TEST_ASSERT_EQUAL_INT(0, unlink(file));
}

#ifdef __linux__

/* As if the container had been created with this device */
static void give_device(const char *id, const char *device)
{
	char path[256];

	snprintf(path, sizeof(path), WORKDIR "/containers/%s/config", id);

	FILE *f = fopen(path, "a");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

	/* Each setting ends with a zero byte */

	TEST_ASSERT_GREATER_THAN_INT(0, fprintf(f, "device=%s%c", device, '\0'));
	TEST_ASSERT_EQUAL_INT(0, fclose(f));
}

/* A register belongs to a container until it is removed, also if it never runs. This only compares the settings: the
 * first container is not created with the command, because this would use the registers of the computer.
 */
void test_devices_of_stopped_container(void)
{
	static const char create_command[] = " create -n other -D /r=mmio,addr=0x1008,size=4 return0 2>&1";
	static const char owned[] = "A container already has the registers from 0x1000 to 0x100f\n";
	char command[256];
	char output[1024];

	create("return0", "id", true, NULL);

	/* As another process that creates it at the same time. It has the lock, and its settings are not there yet. */

	int fd = open(WORKDIR "/containers", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(0, flock(fd, LOCK_SH));

	snprintf(command, sizeof(command), "timeout 1 " OCRE_PATH "%s", create_command);
	TEST_ASSERT_EQUAL_INT_MESSAGE(124, run(command, output, sizeof(output)), output);

	/* Without such a device, nobody has to wait */

	TEST_ASSERT_EQUAL_INT_MESSAGE(
		0, run(TIMEOUT OCRE_PATH " create -n free -D /n=null return0 2>&1", output, sizeof(output)), output);

	give_device("id", "/r=mmio,addr=0x1000,size=16");
	close(fd);

	snprintf(command, sizeof(command), TIMEOUT OCRE_PATH "%s", create_command);
	TEST_ASSERT_NOT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, owned), output);

	/* It was not created, and the other containers can still be */

	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "other", NULL));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm free", output, sizeof(output)));

	/* If nobody can read what the first one has, it still belongs to it */

	TEST_ASSERT_EQUAL_INT(0, rename(WORKDIR "/containers/id/config", WORKDIR "/config"));
	TEST_ASSERT_EQUAL_INT(0, symlink("config", WORKDIR "/containers/id/config"));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(command, output, sizeof(output)));
	TEST_ASSERT_NOT_NULL_MESSAGE(
		strstr(output, "Failed to open container 'id': Too many levels of symbolic links\n"), output);

	/* This is not silent either */

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " boot 2>&1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("Failed to open container 'id': Too many levels of symbolic links\n", output);
	TEST_ASSERT_EQUAL_INT(0, rename(WORKDIR "/config", WORKDIR "/containers/id/config"));
}

#else
SKIPPED_TEST(test_devices_of_stopped_container, "The builds for other POSIX systems do not have the driver mmio")
#endif

/* The option "-w" comes first, then OCRE_WORKDIR, and then the default directory */
void test_workdir_variable(void)
{
	char cwd[512];
	char command[2048];
	char output[4096];

	TEST_ASSERT_NOT_NULL(getcwd(cwd, sizeof(cwd)));
	TEST_ASSERT_NOT_NULL(create(SLEEP_IMAGE, "default", true, NULL));

	/* The supervisor also works if the path is relative, and the next command is in another directory */

	snprintf(command, sizeof(command),
		 "rm -rf ./other ./third && OCRE_WORKDIR=./other " OCRE_PATH " ps > /dev/null && " OCRE_PATH
		 " save " SLEEP_IMAGE " | OCRE_WORKDIR=./other " OCRE_PATH
		 " load > /dev/null && OCRE_WORKDIR=./other " OCRE_PATH " run -d -n id --restart always " SLEEP_IMAGE
		 " && cd / && export OCRE_WORKDIR='%s/other' && "
		 "ocre() { '%s/" OCRE_PATH "' \"$@\" 2>&1; } && ocre ps && ocre shutdown && ocre ps && ocre boot && "
		 "ocre ps && ocre kill id && ocre wait id && ocre rm id",
		 cwd, cwd);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), output);
	TEST_ASSERT_EQUAL_STRING("id\n"
				 "ID\tSTATUS\tIMAGE\nid\tRUNNING\t" SLEEP_IMAGE "\n"
				 "ID\tSTATUS\tIMAGE\nid\tSTOPPED\t" SLEEP_IMAGE "\n"
				 "Starting container 'id'\n"
				 "ID\tSTATUS\tIMAGE\nid\tRUNNING\t" SLEEP_IMAGE "\n"
				 "id\n137\nid\n",
				 output);

	/* The option has priority */

	TEST_ASSERT_EQUAL_INT(0, run("OCRE_WORKDIR=./other " OCRE_PATH " -w ./third ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, access("./third/images", F_OK));

	/* As if it was not there */

	TEST_ASSERT_EQUAL_INT(0, run("OCRE_WORKDIR= " OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "default\tCREATED\t"));

	/* The same as with the option */

	TEST_ASSERT_EQUAL_INT(0, run("a=$(" OCRE_PATH " -w /does/not/exist ps 2>&1); echo $?; "
				     "b=$(OCRE_WORKDIR=/does/not/exist " OCRE_PATH " ps 2>&1); echo $?; "
				     "[ -n \"$a\" ] && [ \"$a\" = \"$b\" ]; rm -rf ./other ./third",
				     output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("1\n1\n", output);
	TEST_ASSERT_LESS_THAN_INT(0, access("/does", F_OK));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_detached_outlives_command);
	RUN_TEST(test_exit_code_is_kept);
	RUN_TEST(test_configuration_is_kept);
	RUN_TEST(test_rootfs_is_kept);
	RUN_TEST(test_detached_output_goes_to_the_log);
	RUN_TEST(test_foreground_uses_the_standard_streams);
	RUN_TEST(test_containers_are_listed_by_age);
	RUN_TEST(test_container_replaced_by_another_process);
	RUN_TEST(test_long_names);
	RUN_TEST(test_long_working_directory);
	RUN_TEST(test_memory_of_the_process);
	RUN_TEST(test_process_crashed);
	RUN_TEST(test_process_hangs);
	RUN_TEST(test_shut_down_with_suspended_supervisor);
	RUN_TEST(test_supervisor_killed);
	RUN_TEST(test_supervisor_killed_while_waiting);
	RUN_TEST(test_command_killed_while_starting);
	RUN_TEST(test_start_fails);
	RUN_TEST(test_invalid_configuration);
	RUN_TEST(test_invalid_names);
	RUN_TEST(test_directory_that_is_not_a_container);
	RUN_TEST(test_ignored_child_signal);
	RUN_TEST(test_interrupt_foreground);
	RUN_TEST(test_kill_foreground_command);
	RUN_TEST(test_foreground_ignores_hang_up);
	RUN_TEST(test_detached_survives_interrupt);
	RUN_TEST(test_terminate_supervisor);
	RUN_TEST(test_status_of_removed_container);
	RUN_TEST(test_control_socket);
	RUN_TEST(test_silent_and_invalid_clients);
	RUN_TEST(test_concurrent_create);
	RUN_TEST(test_concurrent_first_use);
	RUN_TEST(test_concurrent_start_and_remove);
	RUN_TEST(test_daemon_in_the_same_directory);
	RUN_TEST(test_working_directory_option);
	RUN_TEST(test_shared_heap_of_each_working_directory);
	RUN_ATTACH_TESTS();
	RUN_TEST(test_restart_always);
	RUN_TEST(test_restart_waiting);
	RUN_TEST(test_restart_on_failure);
	RUN_TEST(test_restart_after_crash);
	RUN_TEST(test_restart_removed_while_waiting);
	RUN_TEST(test_concurrent_boot);
	RUN_TEST(test_follow_log_after_boot);
	RUN_TEST(test_boot_with_invalid_container);
	RUN_TEST(test_shutdown_with_unreadable_container);
	RUN_TEST(test_restart_invalid);
	RUN_TEST(test_cli_auto_remove);
	RUN_TEST(test_auto_remove_exit_code);
	RUN_TEST(test_auto_remove_short_containers);
	RUN_TEST(test_auto_remove_failures);
	RUN_TEST(test_remove_too_late);
	RUN_TEST(test_volume_lock);
	RUN_TEST(test_login_lock);
	RUN_TEST(test_devices_of_stopped_container);
	RUN_TEST(test_workdir_variable);
	return UNITY_END();
}
